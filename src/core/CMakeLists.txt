configure_file(Version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/core/Version.h @ONLY)

add_library(sc_core STATIC
  OccHandle.h
  OccCompat.h
  Units.h
  Units.cpp
  OcctInfo.h
  OcctInfo.cpp
  Memory.h
  Memory.cpp
  Document.h
  Document.cpp
  StepCamera.h
  FileFormat.h
  FileFormat.cpp
  CompressedStep.h
  CompressedStep.cpp
  StepImporter.h
  StepImporter.cpp
  DocumentCache.h
  DocumentCache.cpp
  AssemblyIndex.h
  AssemblyIndex.cpp
  AssemblyEditor.h
  AssemblyEditor.cpp
  Mate.h
  Mate.cpp
  Pattern.h
  Pattern.cpp
  Measure.h
  Measure.cpp
  Measurement.h
  Measurement.cpp
  PmiText.h
  PmiText.cpp
  PmiModel.h
  PmiModel.cpp
  ProgressBridge.h
  GeometryExport.h
  GeometryExport.cpp
  PartsList.h
  PartsList.cpp
  Clash.h
  Clash.cpp
  PartMesh.h
  PartMesh.cpp
  MeshDistance.h
  MeshDistance.cpp
  Comparison.h
  Comparison.cpp
  WallThickness.h
  WallThickness.cpp
  GeometryCheck.h
  GeometryCheck.cpp
  Markup.h
  Markup.cpp
  ExplodeLayout.h
  ExplodeLayout.cpp
  SectionCap.h
  SectionCap.cpp
)
add_library(sc::core ALIAS sc_core)

# Core must stay free of Qt so it can be unit tested headless and reused by CLI tools.
# It links OCCT's visualization toolkits only for meshing parameters shared with the viewer.
target_include_directories(sc_core PUBLIC
  ${PROJECT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_BINARY_DIR}/generated)
find_package(ZLIB REQUIRED)
target_link_libraries(sc_core PUBLIC sc::occt_foundation sc::occt_data sc::occt_visual)
target_link_libraries(sc_core PRIVATE ZLIB::ZLIB)
sc_target_defaults(sc_core)
