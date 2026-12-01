#include "core/DocumentCache.h"

#include "core/OccCompat.h"
#include "core/OccHandle.h"
#include "core/Version.h"

#include <BRep_Tool.hxx>
#include <BinXCAFDrivers.hxx>
#include <BinXCAFDrivers_DocumentStorageDriver.hxx>
#include <Message.hxx>
#include <PCDM_ReaderStatus.hxx>
#include <Prs3d_Drawer.hxx>
#include <Standard_Failure.hxx>
#include <Standard_Version.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

namespace sc::core {

namespace fs = std::filesystem;

namespace {

// Bump when the entry layout or what is stored in it changes.
constexpr int CacheFormatVersion = 2; // 2: the STEP header's originating system
constexpr const char* MetaMagic = "SCMETA";

// --- Hashing --------------------------------------------------------------------

class Fnv1a64 {
public:
  void add(const void* data, size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) {
      _state = (_state ^ bytes[i]) * 0x100000001b3ull;
    }
  }
  void add(std::string_view text) {
    addU64(text.size());
    add(text.data(), text.size());
  }
  void addU64(std::uint64_t value) { add(&value, sizeof value); }
  void addDouble(double value) { add(&value, sizeof value); }
  std::uint64_t value() const { return _state; }

private:
  std::uint64_t _state = 0xcbf29ce484222325ull;
};

constexpr std::uint64_t Block = std::uint64_t{1} << 20; // 1 MiB
constexpr int SampleBlocks = 6;
constexpr size_t SampleSize = 64 * 1024;

fs::path pathFromUtf8(const std::string& utf8) {
#if defined(_WIN32)
  return fs::u8path(utf8);
#else
  return fs::path(utf8);
#endif
}

std::string toHex(std::uint64_t value) {
  char buffer[17];
  std::snprintf(buffer, sizeof buffer, "%016llx", static_cast<unsigned long long>(value));
  return buffer;
}

// --- Meta (sidecar) file ----------------------------------------------------------
// Whitespace-separated tokens; strings are length-prefixed ("5:hello") and doubles are
// stored as the hex of their IEEE bit pattern, so they round-trip exactly.

std::uint64_t bitsOf(double value) {
  std::uint64_t bits = 0;
  std::memcpy(&bits, &value, sizeof bits);
  return bits;
}

double doubleOf(std::uint64_t bits) {
  double value = 0.0;
  std::memcpy(&value, &bits, sizeof value);
  return value;
}

class MetaWriter {
public:
  explicit MetaWriter(std::ostream& os) : _os(os) {}
  void i(long long v) { _os << v << '\n'; }
  void d(double v) { _os << std::hex << bitsOf(v) << std::dec << '\n'; }
  void s(const std::string& v) {
    _os << v.size() << ':';
    _os.write(v.data(), static_cast<std::streamsize>(v.size()));
    _os << '\n';
  }
  void word(const char* v) { _os << v << '\n'; }
  void pnt(const gp_Pnt& point) {
    d(point.X());
    d(point.Y());
    d(point.Z());
  }
  void dir(const gp_Dir& v) {
    d(v.X());
    d(v.Y());
    d(v.Z());
  }
  void opt(const std::optional<double>& v) {
    i(v ? 1 : 0);
    d(v.value_or(0.0));
  }

private:
  std::ostream& _os;
};

class MetaReader {
public:
  explicit MetaReader(std::istream& is) : _is(is) {}
  bool ok() const { return !_failed && !_is.fail(); }
  long long i() {
    long long v = 0;
    _is >> v;
    return v;
  }
  double d() {
    std::uint64_t bits = 0;
    _is >> std::hex >> bits >> std::dec;
    return doubleOf(bits);
  }
  std::string s() {
    size_t size = 0;
    char colon = 0;
    _is >> size >> colon;
    if (!_is || colon != ':' || size > (std::size_t{1} << 28)) {
      _failed = true;
      return {};
    }
    std::string out(size, '\0');
    _is.read(out.data(), static_cast<std::streamsize>(size));
    return out;
  }
  std::string word() {
    std::string v;
    _is >> v;
    return v;
  }
  gp_Pnt pnt() {
    const double x = d();
    const double y = d();
    const double z = d();
    return gp_Pnt(x, y, z);
  }
  // gp_Dir renormalizes, so a stored unit vector may differ from the original by an ulp.
  gp_Dir dir() {
    const double x = d();
    const double y = d();
    const double z = d();
    if (std::abs(x) + std::abs(y) + std::abs(z) < 1e-9) {
      _failed = true;
      return gp_Dir();
    }
    return gp_Dir(x, y, z);
  }
  std::optional<double> opt() {
    const bool has = i() != 0;
    const double v = d();
    return has ? std::optional<double>(v) : std::nullopt;
  }

private:
  std::istream& _is;
  bool _failed = false;
};

void writeMeta(std::ostream& os, const Document& document, const std::vector<ImportMessage>& messages,
               int rootCount, int uniqueParts) {
  MetaWriter writer(os);
  writer.word(MetaMagic);
  writer.i(CacheFormatVersion);
  writer.s(document.sourcePath());
  writer.s(document.fileUnitName());
  writer.i(document.fileUnit() ? static_cast<int>(*document.fileUnit()) : -1);
  writer.s(document.originatingSystem());
  writer.i(rootCount);
  writer.i(uniqueParts);
  writer.i(static_cast<long long>(document.cameras().size()));
  for (const StepCamera& camera : document.cameras()) {
    writer.s(camera.name);
    writer.pnt(camera.location);
    writer.dir(camera.axis);
    writer.dir(camera.refDirection);
    writer.i(camera.perspective);
    writer.pnt(camera.projectionPoint);
    writer.d(camera.viewPlaneDistance);
    writer.opt(camera.frontPlaneDistance);
    writer.opt(camera.backPlaneDistance);
    writer.i(camera.frontPlaneClipping);
    writer.i(camera.backPlaneClipping);
    writer.i(camera.sidesClipping);
    writer.d(camera.windowWidth);
    writer.d(camera.windowHeight);
    writer.d(camera.windowCenterX);
    writer.d(camera.windowCenterY);
  }
  writer.i(static_cast<long long>(messages.size()));
  for (const ImportMessage& message : messages) {
    writer.i(static_cast<int>(message.severity));
    writer.i(message.count);
    writer.s(message.text);
  }
  writer.word("END"); // detects truncated files
}

bool readMeta(std::istream& is, Document& document, std::vector<ImportMessage>& messages, int& rootCount,
              int& uniqueParts) {
  MetaReader reader(is);
  if (reader.word() != MetaMagic || reader.i() != CacheFormatVersion) {
    return false;
  }
  document.setSourcePath(reader.s());
  std::string unitName = reader.s();
  const int unit = static_cast<int>(reader.i());
  if (unit < -1 || unit > static_cast<int>(LengthUnit::Foot)) {
    return false;
  }
  document.setFileUnit(std::move(unitName),
                       unit >= 0 ? std::optional<LengthUnit>(static_cast<LengthUnit>(unit)) : std::nullopt);
  document.setOriginatingSystem(reader.s());
  rootCount = static_cast<int>(reader.i());
  uniqueParts = static_cast<int>(reader.i());

  const long long cameraCount = reader.i();
  if (!reader.ok() || cameraCount < 0 || cameraCount > 1000000) {
    return false;
  }
  std::vector<StepCamera> cameras;
  for (long long cameraIndex = 0; cameraIndex < cameraCount && reader.ok(); ++cameraIndex) {
    StepCamera camera;
    camera.name = reader.s();
    camera.location = reader.pnt();
    camera.axis = reader.dir();
    camera.refDirection = reader.dir();
    camera.perspective = reader.i() != 0;
    camera.projectionPoint = reader.pnt();
    camera.viewPlaneDistance = reader.d();
    camera.frontPlaneDistance = reader.opt();
    camera.backPlaneDistance = reader.opt();
    camera.frontPlaneClipping = reader.i() != 0;
    camera.backPlaneClipping = reader.i() != 0;
    camera.sidesClipping = reader.i() != 0;
    camera.windowWidth = reader.d();
    camera.windowHeight = reader.d();
    camera.windowCenterX = reader.d();
    camera.windowCenterY = reader.d();
    cameras.push_back(std::move(camera));
  }
  const long long messageCount = reader.i();
  if (!reader.ok() || messageCount < 0 || messageCount > 10000000) {
    return false;
  }
  for (long long messageIndex = 0; messageIndex < messageCount && reader.ok(); ++messageIndex) {
    ImportMessage message;
    const int severity = static_cast<int>(reader.i());
    if (severity < 0 || severity > static_cast<int>(ImportMessage::Severity::Error)) {
      return false;
    }
    message.severity = static_cast<ImportMessage::Severity>(severity);
    message.count = static_cast<int>(reader.i());
    message.text = reader.s();
    messages.push_back(std::move(message));
  }
  if (!reader.ok() || reader.word() != "END") {
    return false;
  }
  document.setCameras(std::move(cameras));
  return true;
}

// --- BinXCAF ----------------------------------------------------------------------

OccHandle<XCAFApp_Application> xcafApplication() {
  static std::once_flag once;
  OccHandle<XCAFApp_Application> app = XCAFApp_Application::GetApplication();
  std::call_once(once, [&app] { BinXCAFDrivers::DefineFormat(app); });
  return app;
}

bool writeBinXCAF(const OccHandle<TDocStd_Document>& doc, std::ostream& out, bool withTriangles = true) {
  // The application's own SaveAs would write without triangulations; drive the
  // storage driver directly so they are included.
  OccHandle<BinXCAFDrivers_DocumentStorageDriver> driver = new BinXCAFDrivers_DocumentStorageDriver();
  driver->SetWithTriangles(Message::DefaultMessenger(), withTriangles);
  driver->Write(doc, out);
  out.flush();
  return out.good();
}

bool writeBinXCAF(const OccHandle<TDocStd_Document>& doc, const fs::path& file) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  return out && writeBinXCAF(doc, out);
}

OccHandle<TDocStd_Document> readBinXCAF(std::istream& in) {
  OccHandle<XCAFApp_Application> app = xcafApplication();
  OccHandle<TDocStd_Document> doc;
  const PCDM_ReaderStatus status = app->Open(in, doc);
  if (status != PCDM_RS_OK || doc.IsNull()) {
    if (!doc.IsNull() && doc->IsOpened()) {
      app->Close(doc);
    }
    return {};
  }
  return doc;
}

OccHandle<TDocStd_Document> readBinXCAF(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) {
    return {};
  }
  return readBinXCAF(in);
}

// An entry without any triangulation would silently force meshing on the UI thread. The
// importer only stores premeshed documents, so a mesh-less entry with faces is damaged.
bool hasTriangulatedFaces(const OccHandle<TDocStd_Document>& doc) {
  OccHandle<XCAFDoc_ShapeTool> tool = XCAFDoc_DocumentTool::ShapeTool(doc->Main());
  occ::LabelSequence labels;
  tool->GetShapes(labels);
  bool anyFace = false;
  for (const TDF_Label& label : labels) {
    if (XCAFDoc_ShapeTool::IsAssembly(label)) {
      continue;
    }
    for (TopExp_Explorer faces(XCAFDoc_ShapeTool::GetShape(label), TopAbs_FACE); faces.More(); faces.Next()) {
      anyFace = true;
      TopLoc_Location location;
      if (!BRep_Tool::Triangulation(TopoDS::Face(faces.Current()), location).IsNull()) {
        return true;
      }
    }
  }
  return !anyFace;
}

} // namespace

namespace {

// Hashes a file's sampled content: the first and last megabyte and blocks in between (hashing a
// whole 500 MB file on a hard disk would defeat the purpose). The caller hashes the size.
bool hashSampledContent(Fnv1a64& hash, const fs::path& path, std::uint64_t size) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return false;
  }
  std::vector<char> buffer;
  const auto hashRange = [&](std::uint64_t offset, size_t length) {
    length = static_cast<size_t>(std::min<std::uint64_t>(length, size > offset ? size - offset : 0));
    if (length == 0) {
      return;
    }
    buffer.resize(length);
    in.clear();
    in.seekg(static_cast<std::streamoff>(offset));
    in.read(buffer.data(), static_cast<std::streamsize>(length));
    const auto got = static_cast<size_t>(std::max<std::streamsize>(in.gcount(), 0));
    hash.addU64(offset);
    hash.add(buffer.data(), got);
  };
  hashRange(0, Block);
  if (size > 2 * Block) {
    hashRange(size - Block, Block);
    const std::uint64_t middle = size - 2 * Block;
    for (int block = 1; block <= SampleBlocks; ++block) {
      hashRange(Block + middle * static_cast<std::uint64_t>(block) / (SampleBlocks + 1), SampleSize);
    }
  } else if (size > Block) {
    hashRange(Block, Block);
  }
  return true;
}

} // namespace

std::string cacheKey(const std::string& utf8Path, std::string_view variant) {
  std::error_code ec;
  const fs::path path = pathFromUtf8(utf8Path);
  const std::uint64_t size = fs::file_size(path, ec);
  if (ec) {
    return {};
  }
  const auto mtime = fs::last_write_time(path, ec);
  if (ec) {
    return {};
  }

  Fnv1a64 hash;
  hash.addU64(CacheFormatVersion);
  hash.add(AppVersion);
  hash.add(OCC_VERSION_COMPLETE);
  hash.add(variant);
  {
    // Mesh parameters of the pre-mesher: a default drawer, like the viewer's.
    OccHandle<Prs3d_Drawer> drawer = new Prs3d_Drawer();
    hash.addDouble(drawer->DeviationCoefficient());
    hash.addDouble(drawer->DeviationAngle());
    hash.addDouble(drawer->MaximalChordialDeviation());
  }
  // Same order as before the content hashing was shared, so existing cache entries keep their keys.
  hash.addU64(size);
  hash.addU64(static_cast<std::uint64_t>(mtime.time_since_epoch().count()));
  if (!hashSampledContent(hash, path, size)) {
    return {};
  }
  return toHex(hash.value());
}

std::string fileFingerprint(const std::string& utf8Path) {
  std::error_code ec;
  const fs::path path = pathFromUtf8(utf8Path);
  const std::uint64_t size = fs::file_size(path, ec);
  if (ec) {
    return {};
  }
  Fnv1a64 hash;
  hash.add(std::string_view("step-complete-file-fingerprint-1"));
  hash.addU64(size);
  if (!hashSampledContent(hash, path, size)) {
    return {};
  }
  return toHex(hash.value());
}

DocumentCache::DocumentCache(fs::path dir, std::uint64_t maxBytes)
    : _dir(std::move(dir)), _maxBytes(maxBytes) {}

fs::path DocumentCache::entryPath(const std::string& key, const char* extension) const {
  return _dir / (key + extension);
}

bool DocumentCache::contains(const std::string& key) const {
  std::error_code ec;
  return !key.empty() && fs::exists(entryPath(key, ".meta"), ec) && fs::exists(entryPath(key, ".cbf"), ec);
}

void DocumentCache::remove(const std::string& key) const {
  std::error_code ec;
  fs::remove(entryPath(key, ".meta"), ec);
  fs::remove(entryPath(key, ".cbf"), ec);
}

std::optional<CachedImport> DocumentCache::load(const std::string& key) const {
  if (!contains(key)) {
    return std::nullopt;
  }
  try {
    CachedImport out;
    auto document = std::make_shared<Document>(readBinXCAF(entryPath(key, ".cbf")));
    bool ok = !document->ocaf().IsNull();
    if (ok) {
      std::ifstream meta(entryPath(key, ".meta"), std::ios::binary);
      ok = meta && readMeta(meta, *document, out.messages, out.rootCount, out.uniqueParts) &&
           hasTriangulatedFaces(document->ocaf());
    }
    if (!ok) {
      document.reset();
      remove(key);
      return std::nullopt;
    }
    out.document = std::move(document);
    // Touch both files so prune() sees this entry as recently used.
    std::error_code ec;
    const auto now = fs::file_time_type::clock::now();
    fs::last_write_time(entryPath(key, ".cbf"), now, ec);
    fs::last_write_time(entryPath(key, ".meta"), now, ec);
    return out;
  } catch (const Standard_Failure&) {
  } catch (const std::exception&) {
  }
  remove(key);
  return std::nullopt;
}

bool DocumentCache::store(const std::string& key, const Document& document,
                          const std::vector<ImportMessage>& messages, int rootCount, int uniqueParts) const {
  if (key.empty() || document.ocaf().IsNull()) {
    return false;
  }
  const fs::path cbf = entryPath(key, ".cbf");
  const fs::path meta = entryPath(key, ".meta");
  const fs::path cbfTmp = entryPath(key, ".cbf.tmp");
  const fs::path metaTmp = entryPath(key, ".meta.tmp");
  std::error_code ec;
  bool ok = false;
  try {
    fs::create_directories(_dir, ec);
    ok = writeBinXCAF(document.ocaf(), cbfTmp);
    if (ok) {
      std::ofstream out(metaTmp, std::ios::binary | std::ios::trunc);
      writeMeta(out, document, messages, rootCount, uniqueParts);
      out.flush();
      ok = out.good();
    }
    if (ok) {
      // The meta file is renamed last: an entry only exists once both are in place.
      fs::rename(cbfTmp, cbf, ec);
      ok = !ec;
    }
    if (ok) {
      fs::rename(metaTmp, meta, ec);
      ok = !ec;
    }
  } catch (const Standard_Failure&) {
    ok = false;
  } catch (const std::exception&) {
    ok = false;
  }
  if (!ok) {
    fs::remove(cbfTmp, ec);
    fs::remove(metaTmp, ec);
    fs::remove(cbf, ec);
    return false;
  }
  prune();
  return true;
}

std::uint64_t DocumentCache::totalBytes() const {
  std::uint64_t total = 0;
  std::error_code ec;
  for (fs::directory_iterator it(_dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code fileEc;
    if (it->is_regular_file(fileEc)) {
      total += it->file_size(fileEc);
    }
  }
  return total;
}

void DocumentCache::prune() const {
  struct Entry {
    std::uint64_t bytes = 0;
    fs::file_time_type mtime{};
  };
  std::map<std::string, Entry> entries; // by key
  std::error_code ec;
  for (fs::directory_iterator it(_dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code fileEc;
    if (!it->is_regular_file(fileEc)) {
      continue;
    }
    const std::string name = it->path().filename().string();
    const size_t dot = name.find('.');
    if (dot == std::string::npos) {
      continue;
    }
    Entry& entry = entries[name.substr(0, dot)];
    entry.bytes += it->file_size(fileEc);
    entry.mtime = std::max(entry.mtime, it->last_write_time(fileEc));
  }
  std::vector<std::pair<std::string, Entry>> ordered(entries.begin(), entries.end());
  std::uint64_t total = 0;
  for (const auto& item : ordered) {
    total += item.second.bytes;
  }
  std::sort(ordered.begin(), ordered.end(),
            [](const auto& a, const auto& b) { return a.second.mtime < b.second.mtime; });
  for (const auto& [key, entry] : ordered) {
    if (total <= _maxBytes) {
      break;
    }
    remove(key);
    fs::remove(entryPath(key, ".cbf.tmp"), ec);
    fs::remove(entryPath(key, ".meta.tmp"), ec);
    total -= std::min(total, entry.bytes);
  }
}

DocumentPtr copyDocument(const Document& source, bool withTriangulations) {
  if (source.ocaf().IsNull()) {
    return {};
  }
  try {
    std::stringstream buffer(std::ios::in | std::ios::out | std::ios::binary);
    if (!writeBinXCAF(source.ocaf(), buffer, withTriangulations)) {
      return {};
    }
    buffer.seekg(0);
    OccHandle<TDocStd_Document> doc = readBinXCAF(buffer);
    if (doc.IsNull()) {
      return {};
    }
    auto copy = std::make_shared<Document>(doc);
    copy->setSourcePath(source.sourcePath());
    copy->setFileUnit(source.fileUnitName(), source.fileUnit());
    copy->setFormat(source.format());
    copy->setCameras(source.cameras());
    return copy;
  } catch (const Standard_Failure&) {
  } catch (const std::exception&) {
  }
  return {};
}

} // namespace sc::core
