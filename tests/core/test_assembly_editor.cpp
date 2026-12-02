#include "TestModels.h"

#include "core/AssemblyEditor.h"
#include "core/AssemblyIndex.h"
#include "core/StepImporter.h"

#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <StlAPI_Writer.hxx>
#include <TopoDS_Shape.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>

#include <gtest/gtest.h>

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace sc;

namespace {

core::NodeId nodeNamed(const core::AssemblyIndex& index, const std::string& name, int occurrence = 0) {
  for (const core::AssemblyNode& node : index.nodes()) {
    if (node.name == name && occurrence-- == 0) {
      return node.id;
    }
  }
  return core::NoNode;
}

gp_Trsf translation(double x, double y, double z) {
  gp_Trsf trsf;
  trsf.SetTranslation(gp_Vec(x, y, z));
  return trsf;
}

gp_XYZ worldOrigin(const core::AssemblyIndex& index, core::NodeId id) {
  return index.node(id).location.Transformation().TranslationPart();
}

void expectNear(const gp_XYZ& actual, const gp_XYZ& expected, double tolerance = 1e-6) {
  EXPECT_NEAR(actual.X(), expected.X(), tolerance);
  EXPECT_NEAR(actual.Y(), expected.Y(), tolerance);
  EXPECT_NEAR(actual.Z(), expected.Z(), tolerance);
}

double totalVolume(const core::AssemblyIndex& index) {
  double volume = 0.0;
  for (const core::NodeId id : index.partInstances()) {
    GProp_GProps props;
    BRepGProp::VolumeProperties(index.worldShape(id), props);
    volume += props.Mass();
  }
  return volume;
}

// Exact for B-reps, meshed or not; from the triangles for a mesh part ('mesh'), which has no surfaces.
Bnd_Box worldBox(const core::AssemblyIndex& index, bool mesh = false) {
  Bnd_Box box;
  for (const core::NodeId id : index.partInstances()) {
    BRepBndLib::AddOptimal(index.worldShape(id), box, mesh, false);
  }
  return box;
}

void expectSameBox(const Bnd_Box& actual, const Bnd_Box& expected, double tolerance) {
  ASSERT_FALSE(actual.IsVoid());
  ASSERT_FALSE(expected.IsVoid());
  expectNear(actual.CornerMin().XYZ(), expected.CornerMin().XYZ(), tolerance);
  expectNear(actual.CornerMax().XYZ(), expected.CornerMax().XYZ(), tolerance);
}

// The FILE_SCHEMA line's schema name, from the saved file's header.
std::string schemaOf(const std::string& path) {
  std::ifstream in(std::filesystem::u8path(path));
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const size_t header = text.find("FILE_SCHEMA");
  const size_t open = text.find('\'', header);
  const size_t close = text.find('\'', open + 1);
  return header == std::string::npos || close == std::string::npos ? std::string()
                                                                   : text.substr(open + 1, close - open - 1);
}

// Copies every root of 'path' into a new assembly, saves it, reads it back, and checks that the
// structure and the geometry's extent survived.
void roundTrip(const std::string& path, const std::string& savedName, bool mesh = false) {
  const core::ImportResult source = core::importModel(path, {false, true, {}});
  ASSERT_TRUE(source.ok) << source.error;
  const core::AssemblyIndex sourceIndex(source.document);
  core::AssemblyEditor editor("Copy");
  ASSERT_FALSE(editor.add(sourceIndex, sourceIndex.roots(), editor.rootPathId()).empty());
  const auto& snapshot = *editor.snapshot();
  EXPECT_EQ(snapshot.partInstances().size(), sourceIndex.partInstances().size());
  EXPECT_EQ(snapshot.uniquePartCount(), sourceIndex.uniquePartCount());

  const std::string saved = test::tempPath(savedName);
  const core::SaveResult result = editor.save(saved, core::LengthUnit::Millimeter);
  ASSERT_TRUE(result.ok) << result.error;
  // AP214, but a mesh part needs AP242's tessellated geometry.
  EXPECT_EQ(schemaOf(saved).rfind(mesh ? "AP242_MANAGED_MODEL" : "AUTOMOTIVE_DESIGN", 0), 0U)
      << schemaOf(saved);
  const core::ImportResult reread = core::importStep(saved, {false, false, {}});
  ASSERT_TRUE(reread.ok) << reread.error;
  const core::AssemblyIndex rereadIndex(reread.document);
  EXPECT_EQ(rereadIndex.roots().size(), 1U);
  EXPECT_EQ(rereadIndex.partInstances().size(), sourceIndex.partInstances().size());
  EXPECT_EQ(rereadIndex.uniquePartCount(), sourceIndex.uniquePartCount());
  const Bnd_Box expected = worldBox(sourceIndex, mesh);
  expectSameBox(worldBox(rereadIndex, mesh), expected, 1e-3 * std::sqrt(expected.SquareExtent()) + 1e-3);
  std::filesystem::remove(saved);
}

const char* const PinName = "Pin \xC3\x98"
                            "6";

struct Source {
  core::DocumentPtr document = test::buildFixtureAssembly(true); // with the hidden pin pair
  core::AssemblyIndex index{document};
  core::NodeId plate = nodeNamed(index, "Base plate");
  core::NodeId firstPair = nodeNamed(index, "Pin pair", 0);
  core::NodeId hiddenPair = nodeNamed(index, "Pin pair", 1);
};

} // namespace

TEST(AssemblyEditor, StartsWithAnEmptyNamedAssembly) {
  core::AssemblyEditor editor("Assembly 1");
  const auto& snapshot = editor.snapshot();
  ASSERT_TRUE(snapshot);
  ASSERT_EQ(snapshot->roots().size(), 1U);
  const core::AssemblyNode& root = snapshot->node(snapshot->roots().front());
  EXPECT_EQ(root.name, "Assembly 1");
  EXPECT_EQ(root.kind, core::NodeKind::Assembly);
  EXPECT_TRUE(snapshot->partInstances().empty());
  EXPECT_EQ(snapshot->pathId(root.id), editor.rootPathId());
  EXPECT_FALSE(editor.canUndo());
  EXPECT_FALSE(editor.canRedo());
}

TEST(AssemblyEditor, AddCopiesInstancesWhereTheyWereWithNamesAndColors) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto added = editor.add(source.index, {source.plate, source.firstPair}, editor.rootPathId());
  ASSERT_EQ(added.size(), 2U);

  const auto& snapshot = *editor.snapshot();
  EXPECT_EQ(snapshot.partInstances().size(), 3U); // the plate and two pins
  EXPECT_EQ(snapshot.uniquePartCount(), 2);
  const core::NodeId plate = snapshot.nodeForPathId(added[0]);
  const core::NodeId pair = snapshot.nodeForPathId(added[1]);
  ASSERT_NE(plate, core::NoNode);
  ASSERT_NE(pair, core::NoNode);
  EXPECT_EQ(snapshot.node(plate).name, "Base plate");
  EXPECT_EQ(snapshot.node(pair).name, "Pin pair");
  EXPECT_EQ(snapshot.node(pair).kind, core::NodeKind::Assembly);
  expectNear(worldOrigin(snapshot, pair), gp_XYZ(10, 10, 10));

  // The plate's red definition color and the second pin's green instance color.
  Quantity_Color color;
  ASSERT_TRUE(XCAFDoc_DocumentTool::ColorTool(snapshot.node(plate).prototypeLabel)
                  ->GetColor(snapshot.node(plate).prototypeLabel, XCAFDoc_ColorSurf, color));
  EXPECT_TRUE(color.IsEqual(Quantity_Color(Quantity_NOC_RED)));
  const core::NodeId secondPin = snapshot.node(pair).children.at(1);
  ASSERT_TRUE(snapshot.node(secondPin).inheritedColor.has_value());
  EXPECT_TRUE(snapshot.node(secondPin).inheritedColor->GetRGB().IsEqual(Quantity_Color(Quantity_NOC_GREEN)));
  EXPECT_EQ(snapshot.node(secondPin).name, PinName);
  expectNear(worldOrigin(snapshot, secondPin), gp_XYZ(30, 10, 10));

  // The user attributes go along with the plate.
  const auto attributes = snapshot.attributes(plate);
  EXPECT_NE(std::find(attributes.begin(), attributes.end(),
                      std::make_pair(std::string("Part number"), std::string("BP-100"))),
            attributes.end());
  EXPECT_NEAR(totalVolume(snapshot), 100.0 * 60 * 10 + 2 * M_PI * 9 * 20, 1e-3);
}

TEST(AssemblyEditor, AddingTheSamePartAgainReusesItsDefinition) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  editor.add(source.index, {source.firstPair}, editor.rootPathId());
  const core::NodeId pin = nodeNamed(source.index, PinName);
  const auto again = editor.add(source.index, {pin}, editor.rootPathId());
  ASSERT_EQ(again.size(), 1U);

  const auto& snapshot = *editor.snapshot();
  EXPECT_EQ(snapshot.partInstances().size(), 3U);
  EXPECT_EQ(snapshot.uniquePartCount(), 1); // the pair's pins and the lone pin share one definition
  const core::NodeId lonePin = snapshot.nodeForPathId(again.front());
  const core::NodeId pairPin = snapshot.node(nodeNamed(snapshot, "Pin pair")).children.at(0);
  EXPECT_EQ(snapshot.prototypeId(lonePin), snapshot.prototypeId(pairPin));
}

TEST(AssemblyEditor, AChosenNodeBringsItsChildrenOnce) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const core::NodeId pinInPair = source.index.node(source.firstPair).children.at(0);
  const auto added = editor.add(source.index, {source.firstPair, pinInPair}, editor.rootPathId());
  EXPECT_EQ(added.size(), 1U);
  EXPECT_EQ(editor.snapshot()->partInstances().size(), 2U);
}

TEST(AssemblyEditor, HiddenSourceInstancesAreCopiedVisible) {
  Source source;
  ASSERT_FALSE(source.index.node(source.hiddenPair).visibleInFile);
  core::AssemblyEditor editor("Assembly 1");
  editor.add(source.index, {source.hiddenPair}, editor.rootPathId());
  for (const core::AssemblyNode& node : editor.snapshot()->nodes()) {
    EXPECT_TRUE(node.visibleInFile) << node.name;
  }
}

TEST(AssemblyEditor, AddAtOriginUsesThePartsOwnCoordinates) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto added =
      editor.add(source.index, {source.firstPair}, editor.rootPathId(), core::AddPlacement::AtOrigin);
  ASSERT_EQ(added.size(), 1U);
  expectNear(worldOrigin(*editor.snapshot(), editor.snapshot()->nodeForPathId(added.front())),
             gp_XYZ(0, 0, 0));
}

TEST(AssemblyEditor, AddRefusesAPartAsParentAndUnknownIds) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto plate = editor.add(source.index, {source.plate}, editor.rootPathId());
  ASSERT_EQ(plate.size(), 1U);
  EXPECT_TRUE(editor.add(source.index, {source.firstPair}, plate.front()).empty());
  EXPECT_TRUE(editor.add(source.index, {source.firstPair}, "0:9:9").empty());
  EXPECT_TRUE(editor.add(source.index, {12345}, editor.rootPathId()).empty());
  EXPECT_FALSE(editor.remove({"0:9:9"}));
  EXPECT_FALSE(editor.remove({editor.rootPathId()})); // the root stays
}

TEST(AssemblyEditor, IdsStayTheSameAcrossEdits) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto pair = editor.add(source.index, {source.firstPair}, editor.rootPathId());
  const auto plate = editor.add(source.index, {source.plate}, editor.rootPathId());
  ASSERT_EQ(pair.size(), 1U);
  const auto before = editor.snapshot();
  const std::string pinId = before->pathId(before->node(before->nodeForPathId(pair.front())).children.at(1));

  editor.remove(plate);
  editor.transform(pair, translation(5, 0, 0));
  const auto& after = *editor.snapshot();
  const core::NodeId pin = after.nodeForPathId(pinId);
  ASSERT_NE(pin, core::NoNode);
  EXPECT_EQ(after.node(pin).name, PinName);
  expectNear(worldOrigin(after, pin), gp_XYZ(35, 10, 10));
}

TEST(AssemblyEditor, SnapshotsDoNotChangeAfterAnEdit) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto pair = editor.add(source.index, {source.firstPair}, editor.rootPathId());
  const auto before = editor.snapshot();
  editor.transform(pair, translation(0, 0, 100));
  editor.remove(pair);
  EXPECT_NE(editor.snapshot(), before);
  EXPECT_EQ(before->partInstances().size(), 2U);
  expectNear(worldOrigin(*before, before->nodeForPathId(pair.front())), gp_XYZ(10, 10, 10));
  EXPECT_TRUE(editor.snapshot()->partInstances().empty());
}

TEST(AssemblyEditor, RemovingTheLastInstanceRemovesItsDefinition) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto plate = editor.add(source.index, {source.plate}, editor.rootPathId());
  editor.add(source.index, {source.firstPair}, editor.rootPathId());
  ASSERT_TRUE(editor.remove(plate));
  const auto& snapshot = *editor.snapshot();
  EXPECT_EQ(snapshot.roots().size(), 1U); // no orphaned plate left as a second root
  EXPECT_EQ(snapshot.uniquePartCount(), 1);
  EXPECT_EQ(nodeNamed(snapshot, "Base plate"), core::NoNode);

  // Removing every instance of an assembly orphans its parts too.
  ASSERT_TRUE(editor.remove({snapshot.pathId(1)}));
  EXPECT_EQ(editor.snapshot()->roots().size(), 1U);
  EXPECT_EQ(editor.snapshot()->nodes().size(), 1U);
}

TEST(AssemblyEditor, DuplicatePutsACopyBesideTheOriginal) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto pair = editor.add(source.index, {source.firstPair}, editor.rootPathId());
  const auto copies = editor.duplicate(pair);
  ASSERT_EQ(copies.size(), 1U);
  EXPECT_NE(copies.front(), pair.front());
  const auto& snapshot = *editor.snapshot();
  const core::NodeId copy = snapshot.nodeForPathId(copies.front());
  ASSERT_NE(copy, core::NoNode);
  EXPECT_EQ(snapshot.node(copy).name, "Pin pair");
  EXPECT_EQ(snapshot.prototypeId(copy), snapshot.prototypeId(snapshot.nodeForPathId(pair.front())));
  expectNear(worldOrigin(snapshot, copy), gp_XYZ(10, 10, 10));
  EXPECT_EQ(snapshot.partInstances().size(), 4U);
}

TEST(AssemblyEditor, SetLocationReplacesThePlacement) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto pair = editor.add(source.index, {source.firstPair}, editor.rootPathId());
  gp_Trsf turned;
  turned.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), M_PI / 2);
  turned.SetTranslationPart(gp_Vec(100, 0, 0));
  ASSERT_TRUE(editor.setLocation(pair.front(), turned));
  ASSERT_TRUE(editor.setLocation(pair.front(), turned)); // the same again: not compounded
  const auto& snapshot = *editor.snapshot();
  const core::NodeId id = snapshot.nodeForPathId(pair.front());
  expectNear(worldOrigin(snapshot, id), gp_XYZ(100, 0, 0));
  // The second pin, 20 mm along the pair's X, now lies along world Y.
  expectNear(worldOrigin(snapshot, snapshot.node(id).children.at(1)), gp_XYZ(100, 20, 0));
}

TEST(AssemblyEditor, TransformMovesInWorldCoordinatesInsideASubAssembly) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  // The pair's parent turned a quarter about Z, so the pins' local X is world Y.
  const auto pair = editor.add(source.index, {source.firstPair}, editor.rootPathId());
  gp_Trsf turned;
  turned.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), M_PI / 2);
  ASSERT_TRUE(editor.setLocation(pair.front(), turned));
  const auto before = editor.snapshot();
  const core::NodeId pairNode = before->nodeForPathId(pair.front());
  const std::string pinId = before->pathId(before->node(pairNode).children.at(1));
  const gp_XYZ start = worldOrigin(*before, before->nodeForPathId(pinId));

  ASSERT_TRUE(editor.transform({pinId}, translation(7, 0, 0)));
  expectNear(worldOrigin(*editor.snapshot(), editor.snapshot()->nodeForPathId(pinId)),
             start + gp_XYZ(7, 0, 0));
}

TEST(AssemblyEditor, MovingAPairAndOneOfItsPinsMovesThePinOnce) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto pair = editor.add(source.index, {source.firstPair}, editor.rootPathId());
  const auto before = editor.snapshot();
  const std::string pinId = before->pathId(before->node(before->nodeForPathId(pair.front())).children.at(0));
  ASSERT_TRUE(editor.transform({pair.front(), pinId}, translation(0, 0, 1)));
  expectNear(worldOrigin(*editor.snapshot(), editor.snapshot()->nodeForPathId(pinId)), gp_XYZ(10, 10, 11));
}

TEST(AssemblyEditor, UndoAndRedoStepThroughEveryEdit) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto pair = editor.add(source.index, {source.firstPair}, editor.rootPathId());
  const auto plate = editor.add(source.index, {source.plate}, editor.rootPathId());
  editor.transform(pair, translation(1, 2, 3));
  const auto copies = editor.duplicate(pair);
  editor.remove(plate);
  ASSERT_EQ(copies.size(), 1U);

  const auto parts = [&] { return editor.snapshot()->partInstances().size(); };
  const auto pairAt = [&] {
    return worldOrigin(*editor.snapshot(), editor.snapshot()->nodeForPathId(pair.front()));
  };
  EXPECT_EQ(parts(), 4U);

  ASSERT_TRUE(editor.undo()); // remove
  EXPECT_EQ(parts(), 5U);
  EXPECT_NE(editor.snapshot()->nodeForPathId(plate.front()), core::NoNode);
  ASSERT_TRUE(editor.undo()); // duplicate
  EXPECT_EQ(parts(), 3U);
  EXPECT_EQ(editor.snapshot()->nodeForPathId(copies.front()), core::NoNode);
  ASSERT_TRUE(editor.undo()); // transform
  expectNear(pairAt(), gp_XYZ(10, 10, 10));
  ASSERT_TRUE(editor.undo()); // add plate
  EXPECT_EQ(parts(), 2U);
  ASSERT_TRUE(editor.undo()); // add pair
  EXPECT_EQ(parts(), 0U);
  EXPECT_EQ(editor.snapshot()->roots().size(), 1U);
  EXPECT_FALSE(editor.canUndo());
  EXPECT_FALSE(editor.undo());

  for (int i = 0; i < 5; ++i) {
    ASSERT_TRUE(editor.redo()) << i;
  }
  EXPECT_FALSE(editor.canRedo());
  EXPECT_EQ(parts(), 4U);
  expectNear(pairAt(), gp_XYZ(11, 12, 13));
  EXPECT_EQ(editor.snapshot()->uniquePartCount(), 1);
}

TEST(AssemblyEditor, AddingAgainAfterUndoCopiesTheDefinitionAgain) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  editor.add(source.index, {source.plate}, editor.rootPathId());
  ASSERT_TRUE(editor.undo());
  const auto again = editor.add(source.index, {source.plate}, editor.rootPathId());
  ASSERT_EQ(again.size(), 1U);
  EXPECT_FALSE(editor.canRedo()); // a new edit ends the redo history
  EXPECT_NEAR(totalVolume(*editor.snapshot()), 100.0 * 60 * 10, 1e-3);
}

TEST(AssemblyEditor, AFailedEditIsNotAnUndoStep) {
  core::AssemblyEditor editor("Assembly 1");
  EXPECT_FALSE(editor.transform({"0:9:9"}, translation(1, 0, 0)));
  EXPECT_FALSE(editor.setLocation(editor.rootPathId(), translation(1, 0, 0)));
  EXPECT_TRUE(editor.duplicate({}).empty());
  EXPECT_FALSE(editor.canUndo());
}

TEST(AssemblyEditor, SaveAndReopenKeepsTheAssembly) {
  Source source;
  core::AssemblyEditor editor("Fixture copy");
  const auto pair = editor.add(source.index, {source.firstPair, source.hiddenPair}, editor.rootPathId());
  editor.add(source.index, {source.plate}, editor.rootPathId());
  editor.transform({pair.at(1)}, translation(0, 30, 0));

  const std::string path = test::tempPath("assembly.step");
  const core::SaveResult saved = editor.save(path, core::LengthUnit::Millimeter);
  ASSERT_TRUE(saved.ok) << saved.error;

  const core::ImportResult imported = core::importStep(path, {false, false, {}});
  ASSERT_TRUE(imported.ok) << imported.error;
  EXPECT_EQ(imported.document->originatingSystem(), core::AssemblyEditor::originatingSystem());
  EXPECT_TRUE(core::AssemblyEditor::isOwnFile(*imported.document));
  const core::AssemblyIndex reread(imported.document);
  ASSERT_EQ(reread.roots().size(), 1U);
  EXPECT_EQ(reread.node(reread.roots().front()).name, "Fixture copy");
  EXPECT_EQ(reread.partInstances().size(), 5U);
  EXPECT_EQ(reread.uniquePartCount(), 2);
  EXPECT_NEAR(totalVolume(reread), totalVolume(*editor.snapshot()), 1e-2);
  expectNear(worldOrigin(reread, nodeNamed(reread, "Pin pair", 1)), gp_XYZ(50, 40, 10), 1e-4);
  const core::NodeId plate = nodeNamed(reread, "Base plate");
  ASSERT_NE(plate, core::NoNode);
  Quantity_Color color;
  const TDF_Label plateDefinition = reread.node(plate).prototypeLabel;
  ASSERT_TRUE(
      XCAFDoc_DocumentTool::ColorTool(plateDefinition)->GetColor(plateDefinition, XCAFDoc_ColorSurf, color));
  EXPECT_TRUE(color.IsEqual(Quantity_Color(Quantity_NOC_RED)));

  const auto reopened = core::AssemblyEditor::reopen(reread);
  ASSERT_TRUE(reopened);
  const auto& snapshot = *reopened->snapshot();
  EXPECT_EQ(snapshot.node(snapshot.roots().front()).name, "Fixture copy");
  EXPECT_EQ(snapshot.partInstances().size(), 5U);
  EXPECT_EQ(snapshot.uniquePartCount(), 2);
  EXPECT_FALSE(reopened->canUndo()); // reopening is the starting point
  EXPECT_NEAR(totalVolume(snapshot), totalVolume(reread), 1e-6);
  std::filesystem::remove(path);
}

TEST(AssemblyEditor, SaveInInchesKeepsMillimetreGeometry) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  editor.add(source.index, {source.plate, source.firstPair}, editor.rootPathId());
  const std::string path = test::tempPath("assembly-inch.step");
  ASSERT_TRUE(editor.save(path, core::LengthUnit::Inch).ok);

  const core::ImportResult imported = core::importStep(path, {false, false, {}});
  ASSERT_TRUE(imported.ok) << imported.error;
  EXPECT_EQ(imported.document->fileUnit(), core::LengthUnit::Inch);
  const core::AssemblyIndex reread(imported.document);
  EXPECT_NEAR(totalVolume(reread), totalVolume(*editor.snapshot()), 1e-2);
  expectNear(worldOrigin(reread, nodeNamed(reread, "Pin pair")), gp_XYZ(10, 10, 10), 1e-4);
  std::filesystem::remove(path);
}

TEST(AssemblyEditor, ReopenRefusesFilesItDidNotWrite) {
  const auto document = test::buildFixtureAssembly(false);
  const std::string path = test::tempPath("not-ours.step");
  ASSERT_TRUE(test::writeStep(document, path));
  const core::ImportResult imported = core::importStep(path, {false, false, {}});
  ASSERT_TRUE(imported.ok);
  EXPECT_FALSE(core::AssemblyEditor::isOwnFile(*imported.document));
  EXPECT_EQ(core::AssemblyEditor::reopen(core::AssemblyIndex(imported.document)), nullptr);
  std::filesystem::remove(path);
}

TEST(AssemblyEditor, AFailedSaveLeavesTheOldFile) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  EXPECT_FALSE(editor.save(test::tempPath("empty.step"), core::LengthUnit::Millimeter).ok); // nothing in it

  editor.add(source.index, {source.plate}, editor.rootPathId());
  const std::string missingFolder = test::tempPath("no-such-folder") + "/assembly.step";
  const core::SaveResult failed = editor.save(missingFolder, core::LengthUnit::Millimeter);
  EXPECT_FALSE(failed.ok);
  EXPECT_FALSE(failed.error.empty());
  EXPECT_FALSE(std::filesystem::exists(missingFolder));

  const std::string path = test::tempPath("kept.step");
  {
    std::ofstream old(path);
    old << "old";
  }
  ASSERT_TRUE(editor.save(path, core::LengthUnit::Millimeter).ok);
  const auto folder = std::filesystem::path(path).parent_path();
  for (const auto& entry : std::filesystem::directory_iterator(folder)) {
    EXPECT_EQ(entry.path().filename().string().rfind(".~kept.step", 0), std::string::npos)
        << "temporary left";
  }
  std::filesystem::remove(path);
}

TEST(AssemblyEditor, AMeshPartSavesAsFacetedGeometry) {
  const TopoDS_Shape box = BRepPrimAPI_MakeBox(10.0, 20.0, 30.0).Shape();
  BRepMesh_IncrementalMesh mesher(box, 0.1);
  const std::string stl = test::tempPath("box.stl");
  StlAPI_Writer writer;
  ASSERT_TRUE(writer.Write(box, stl.c_str()));
  roundTrip(stl, "mesh-assembly.step", true);
  std::filesystem::remove(stl);
}

// The real-world models from tests/data/fetch.sh: AP203 and AP214 assemblies, and AP242 files with
// PMI (which is not copied). Skipped unless SC_TEST_DATA_DIR points at the downloads.
class AssemblyEditorModels : public testing::TestWithParam<const char*> {};

TEST_P(AssemblyEditorModels, CopySaveAndReadBack) {
  const char* dir = std::getenv("SC_TEST_DATA_DIR");
  const auto path = dir == nullptr ? std::filesystem::path() : std::filesystem::path(dir) / GetParam();
  if (path.empty() || !std::filesystem::exists(path)) {
    GTEST_SKIP() << GetParam() << " not available (run tests/data/fetch.sh and set SC_TEST_DATA_DIR)";
  }
  roundTrip(path.string(), std::string("copy-") + GetParam());
}

INSTANTIATE_TEST_SUITE_P(Models, AssemblyEditorModels,
                         testing::Values("as1-oc-214.stp", "as1_pe_203.stp", "nist_ctc_01_asme1_ap242-e1.stp",
                                         "nist_ctc_02_asme1_ap242-e2.stp", "nist_ctc_03_asme1_ap242-e2.stp",
                                         "nist_ctc_04_asme1_ap242-e1.stp", "nist_ctc_05_asme1_ap242-e1.stp",
                                         "nist_ftc_06_asme1_ap242-e2.stp", "nist_ftc_07_asme1_ap242-e2.stp",
                                         "nist_ftc_10_asme1_ap242-e2.stp"),
                         [](const testing::TestParamInfo<const char*>& info) {
                           std::string name = info.param;
                           for (char& character : name) {
                             if (std::isalnum(static_cast<unsigned char>(character)) == 0) {
                               character = '_';
                             }
                           }
                           return name;
                         });

TEST(AssemblyEditor, AMoveKeepsTheSnapshotsDocumentAndSavingUsesAnExactCopy) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto pair = editor.add(source.index, {source.firstPair}, editor.rootPathId());
  const auto added = editor.snapshot();
  EXPECT_TRUE(added->documentHasPlacements());
  EXPECT_EQ(editor.exactSnapshot(), added);

  // A move: the same document, the new placements in the nodes only.
  ASSERT_TRUE(editor.transform(pair, translation(0, 0, 25)));
  const auto moved = editor.snapshot();
  EXPECT_EQ(moved->document(), added->document());
  EXPECT_FALSE(moved->documentHasPlacements());
  const core::NodeId pairNode = moved->nodeForPathId(pair.front());
  expectNear(worldOrigin(*moved, pairNode), gp_XYZ(10, 10, 35));
  expectNear(worldOrigin(*moved, moved->node(pairNode).children.at(1)), gp_XYZ(30, 10, 35));
  Bnd_Box box;
  BRepBndLib::AddOptimal(moved->worldShape(moved->node(pairNode).children.at(0)), box, false, false);
  EXPECT_NEAR(box.CornerMin().Z(), 35.0, 1e-6); // shapes are placed from the nodes

  // The exact snapshot has its own document with the same placements and ids; it is kept.
  const auto exact = editor.exactSnapshot();
  EXPECT_TRUE(exact->documentHasPlacements());
  EXPECT_NE(exact->document(), moved->document());
  EXPECT_EQ(exact->pathIds(), moved->pathIds());
  expectNear(worldOrigin(*exact, exact->nodeForPathId(pair.front())), gp_XYZ(10, 10, 35));
  EXPECT_EQ(editor.exactSnapshot(), exact);

  // Undoing and redoing the move stays on the document; a structural edit copies it again.
  ASSERT_TRUE(editor.undo());
  EXPECT_EQ(editor.snapshot()->document(), added->document());
  expectNear(worldOrigin(*editor.snapshot(), pairNode), gp_XYZ(10, 10, 10));
  ASSERT_TRUE(editor.redo());
  expectNear(worldOrigin(*editor.snapshot(), pairNode), gp_XYZ(10, 10, 35));
  editor.duplicate(pair);
  EXPECT_TRUE(editor.snapshot()->documentHasPlacements());
  EXPECT_NE(editor.snapshot()->document(), added->document());

  // Saving after a move writes where the parts are now; the lagging snapshot is refused.
  ASSERT_TRUE(editor.transform(pair, translation(0, 0, -5)));
  EXPECT_FALSE(
      core::saveAssembly(*editor.snapshot(), test::tempPath("refused.step"), core::LengthUnit::Millimeter)
          .ok);
  const std::string path = test::tempPath("moved.step");
  ASSERT_TRUE(editor.save(path, core::LengthUnit::Millimeter).ok);
  const core::ImportResult reread = core::importStep(path, {false, false, {}});
  ASSERT_TRUE(reread.ok);
  const core::AssemblyIndex rereadIndex(reread.document);
  expectNear(worldOrigin(rereadIndex, nodeNamed(rereadIndex, "Pin pair", 0)), gp_XYZ(10, 10, 30), 1e-4);
  std::filesystem::remove(path);
}

TEST(AssemblyEditor, GroupAndUngroupKeepWorldPlacements) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto added = editor.add(source.index, {source.plate, source.firstPair}, editor.rootPathId());
  ASSERT_EQ(added.size(), 2U);
  ASSERT_TRUE(editor.transform({added[1]}, translation(0, 0, 5)));
  const double volume = totalVolume(*editor.snapshot());

  const std::string group = editor.group(added, "Group 1");
  ASSERT_FALSE(group.empty());
  {
    const auto& snapshot = *editor.snapshot();
    const core::NodeId node = snapshot.nodeForPathId(group);
    ASSERT_NE(node, core::NoNode);
    EXPECT_EQ(snapshot.node(node).name, "Group 1");
    EXPECT_EQ(snapshot.node(node).kind, core::NodeKind::Assembly);
    EXPECT_EQ(snapshot.node(node).children.size(), 2U);
    EXPECT_EQ(snapshot.node(snapshot.roots().front()).children.size(), 1U);
    expectNear(worldOrigin(snapshot, nodeNamed(snapshot, "Pin pair")), gp_XYZ(10, 10, 15)); // unmoved
    EXPECT_NEAR(totalVolume(snapshot), volume, 1e-6);
  }

  // Ungroup: back under the root, where they were.
  const auto lifted = editor.ungroup(group);
  ASSERT_EQ(lifted.size(), 2U);
  const auto& snapshot = *editor.snapshot();
  EXPECT_EQ(snapshot.node(snapshot.roots().front()).children.size(), 2U);
  EXPECT_EQ(nodeNamed(snapshot, "Group 1"), core::NoNode); // its definition went with it
  expectNear(worldOrigin(snapshot, snapshot.nodeForPathId(lifted[1])), gp_XYZ(10, 10, 15));
  EXPECT_EQ(snapshot.node(snapshot.nodeForPathId(lifted[1])).name, "Pin pair");

  ASSERT_TRUE(editor.undo()); // ungroup
  EXPECT_NE(editor.snapshot()->nodeForPathId(group), core::NoNode);
  ASSERT_TRUE(editor.undo()); // group
  EXPECT_NE(editor.snapshot()->nodeForPathId(added[0]), core::NoNode);
}

TEST(AssemblyEditor, AnUngroupedGroupsColorStaysOnItsParts) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto pair = editor.add(source.index, {source.firstPair}, editor.rootPathId());
  const auto parts = editor.ungroup(pair.front());
  ASSERT_EQ(parts.size(), 2U);
  // The second pin's own green came along; the first pin had none and stays uncolored.
  const auto& snapshot = *editor.snapshot();
  EXPECT_FALSE(snapshot.node(snapshot.nodeForPathId(parts[0])).inheritedColor.has_value());
  ASSERT_TRUE(snapshot.node(snapshot.nodeForPathId(parts[1])).inheritedColor.has_value());
  EXPECT_TRUE(snapshot.node(snapshot.nodeForPathId(parts[1]))
                  .inheritedColor->GetRGB()
                  .IsEqual(Quantity_Color(Quantity_NOC_GREEN)));
  EXPECT_TRUE(editor.ungroup(parts[0]).empty()); // a part has nothing to ungroup
}

TEST(AssemblyEditor, ReparentMovesIntoASubAssemblyWhereItWas) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto added = editor.add(source.index, {source.plate, source.firstPair}, editor.rootPathId());
  const auto moved = editor.reparent({added[0]}, added[1]); // the plate into the pair
  ASSERT_EQ(moved.size(), 1U);
  const auto& snapshot = *editor.snapshot();
  const core::NodeId plate = snapshot.nodeForPathId(moved.front());
  ASSERT_NE(plate, core::NoNode);
  EXPECT_EQ(snapshot.pathId(snapshot.node(plate).parent), added[1]);
  expectNear(worldOrigin(snapshot, plate), gp_XYZ(0, 0, 0));

  EXPECT_TRUE(editor.reparent({added[1]}, added[1]).empty());                // into itself
  EXPECT_TRUE(editor.reparent({added[1]}, editor.rootPathId()).size() == 0); // already there
  const std::string pinId = snapshot.pathId(snapshot.node(snapshot.nodeForPathId(added[1])).children.at(0));
  EXPECT_TRUE(editor.reparent({added[1]}, pinId).empty()); // into a part
}

TEST(AssemblyEditor, AGroupCannotHoldTheSubAssemblyItSitsIn) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto pairs = editor.add(source.index, {source.firstPair, source.hiddenPair}, editor.rootPathId());
  ASSERT_EQ(pairs.size(), 2U);
  // Both pairs share one definition: grouping a pin of the first with the second pair would put
  // that definition inside itself.
  ASSERT_TRUE(editor.undo());
  ASSERT_TRUE(editor.redo()); // one step to undo: the add
  const auto before = editor.snapshot();
  const std::string pinId = before->pathId(before->node(before->nodeForPathId(pairs[0])).children.at(0));
  EXPECT_TRUE(editor.group({pinId, pairs[1]}, "Loop").empty());
  EXPECT_EQ(editor.snapshot(), before); // nothing changed
  ASSERT_TRUE(editor.undo());
  EXPECT_FALSE(editor.canUndo()); // and no step was added
}

TEST(AssemblyEditor, RenameTheInstanceOrTheDefinition) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto pairs = editor.add(source.index, {source.firstPair, source.hiddenPair}, editor.rootPathId());
  ASSERT_TRUE(editor.rename(pairs[0], "Left pair", core::AssemblyEditor::RenameTarget::Instance));
  EXPECT_EQ(editor.snapshot()->node(editor.snapshot()->nodeForPathId(pairs[0])).name, "Left pair");
  EXPECT_EQ(editor.snapshot()->node(editor.snapshot()->nodeForPathId(pairs[1])).name, "Pin pair");

  ASSERT_TRUE(editor.rename(pairs[1], "Dowel pair", core::AssemblyEditor::RenameTarget::Definition));
  const auto& snapshot = *editor.snapshot();
  EXPECT_EQ(snapshot.node(snapshot.nodeForPathId(pairs[1])).name, "Dowel pair");
  EXPECT_EQ(snapshot.node(snapshot.nodeForPathId(pairs[0])).name, "Left pair"); // its own name wins
  EXPECT_EQ(snapshot.node(snapshot.nodeForPathId(pairs[0])).prototypeName, "Dowel pair");

  ASSERT_TRUE(editor.rename(editor.rootPathId(), "Fixture B", core::AssemblyEditor::RenameTarget::Instance));
  EXPECT_EQ(editor.snapshot()->node(editor.snapshot()->roots().front()).name, "Fixture B");
  EXPECT_FALSE(
      editor.rename(pairs[0], "Left pair", core::AssemblyEditor::RenameTarget::Instance)); // no change
  EXPECT_FALSE(editor.rename(pairs[0], "", core::AssemblyEditor::RenameTarget::Instance));
}

TEST(AssemblyEditor, MakeUniqueStopsSharingTheSubAssembly) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto pairs = editor.add(source.index, {source.firstPair, source.hiddenPair}, editor.rootPathId());
  const auto& before = *editor.snapshot();
  EXPECT_EQ(before.instanceCount(before.nodeForPathId(pairs[0])), 2);

  const std::string unique = editor.makeUnique(pairs[0]);
  ASSERT_FALSE(unique.empty());
  const auto snapshot = editor.snapshot();
  const core::NodeId own = snapshot->nodeForPathId(unique);
  const core::NodeId other = snapshot->nodeForPathId(pairs[1]);
  EXPECT_EQ(snapshot->instanceCount(own), 1);
  EXPECT_NE(snapshot->prototypeId(own), snapshot->prototypeId(other));
  EXPECT_EQ(snapshot->uniquePartCount(), 1); // the pins are still one part
  expectNear(worldOrigin(*snapshot, own), gp_XYZ(10, 10, 10));

  // Moving a pin inside the unique copy leaves the other pair alone.
  const std::string pin = snapshot->pathId(snapshot->node(own).children.at(0));
  const std::string otherPin = snapshot->pathId(snapshot->node(other).children.at(0));
  ASSERT_TRUE(editor.transform({pin}, translation(0, 0, 7)));
  expectNear(worldOrigin(*editor.snapshot(), editor.snapshot()->nodeForPathId(otherPin)), gp_XYZ(50, 10, 10));
  EXPECT_TRUE(editor.makeUnique(pin).empty()); // a part
}

TEST(AssemblyEditor, PatternAddsCopiesAsOneStep) {
  Source source;
  core::AssemblyEditor editor("Assembly 1");
  const auto pair = editor.add(source.index, {source.firstPair}, editor.rootPathId());
  core::PatternSpec spec;
  spec.kind = core::PatternSpec::Kind::Circular;
  spec.axis = gp_Ax1(gp_Pnt(0, 0, 0), gp::DZ());
  spec.count = 4;
  const auto copies = editor.pattern(pair, spec);
  ASSERT_EQ(copies.size(), 3U);
  const auto& snapshot = *editor.snapshot();
  EXPECT_EQ(snapshot.partInstances().size(), 8U);
  EXPECT_EQ(snapshot.uniquePartCount(), 1);
  expectNear(worldOrigin(snapshot, snapshot.nodeForPathId(copies[0])), gp_XYZ(-10, 10, 10)); // a quarter turn
  EXPECT_EQ(snapshot.node(snapshot.nodeForPathId(copies[0])).name, "Pin pair");
  ASSERT_TRUE(editor.undo());
  EXPECT_EQ(editor.snapshot()->partInstances().size(), 2U);
  spec.count = 1;
  EXPECT_TRUE(editor.pattern(pair, spec).empty());
}

TEST(AssemblyIndex, PlacementsOnlyFromTheSameStructure) {
  const core::AssemblyIndex fixture(test::buildFixtureAssembly(false));
  const core::AssemblyIndex other(test::buildFixtureAssembly(true));
  EXPECT_NO_THROW((void)fixture.withPlacementsOf(other)); // the same tree, one instance hidden
  core::AssemblyEditor editor("Assembly 1");
  EXPECT_THROW((void)fixture.withPlacementsOf(*editor.snapshot()), std::invalid_argument);
}

TEST(AssemblyIndex, IdentityNeedsOneIdPerNode) {
  const auto document = test::buildFixtureAssembly(false);
  EXPECT_THROW(core::AssemblyIndex(document, core::AssemblyIndex::Identity{{"a"}, {"b"}}),
               std::invalid_argument);
  const core::AssemblyIndex plain(document);
  core::AssemblyIndex::Identity identity;
  for (size_t i = 0; i < plain.nodes().size(); ++i) {
    identity.pathIds.push_back("p" + std::to_string(i));
    identity.prototypeIds.push_back("d" + std::to_string(i));
  }
  const core::AssemblyIndex renamed(document, identity);
  EXPECT_EQ(renamed.pathId(2), "p2");
  EXPECT_EQ(renamed.prototypeId(2), "d2");
  EXPECT_EQ(renamed.nodeForPathId("p3"), 3);
  EXPECT_EQ(renamed.pathIds(), identity.pathIds);
}
