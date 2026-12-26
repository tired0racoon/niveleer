// Exact geometry exchange: STEP (ISO 10303), IGES and OpenCascade BREP. Models
// stay editable in other CAD systems (faces, not triangles).
// SPDX-License-Identifier: MIT
#include "common.h"

#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <IGESControl_Controller.hxx>
#include <IGESControl_Reader.hxx>
#include <IGESControl_Writer.hxx>
#include <Interface_Static.hxx>
#include <STEPControl_Reader.hxx>
#include <STEPControl_Writer.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Shell.hxx>

namespace formats {
namespace {

// The STEP translator wants a narrow path: UTF-8 -> native.
std::string nativePath(const char* utf8) { return pathOf(utf8).string(); }

TopoDS_Shape readBrepText(const char* text) {
    std::istringstream in{std::string(text)};
    TopoDS_Shape s;
    BRep_Builder b;
    BRepTools::Read(s, in, b);
    return s;
}

std::string brepText(const TopoDS_Shape& s) {
    std::ostringstream out;
    BRepTools::Write(s, out);
    return out.str();
}

// The visible bodies of the document as shapes, with their names.
std::vector<std::pair<std::string, TopoDS_Shape>> visibleShapes(IExportContext& ctx, IReporter& rep) {
    std::vector<std::pair<std::string, TopoDS_Shape>> out;
    for (std::size_t i = 0; i < ctx.bodyCount(); ++i) {
        if (!ctx.bodyVisible(i)) continue;
        const char* text = ctx.bodyBrep(i);
        TopoDS_Shape s;
        try {
            if (text && *text) s = readBrepText(text);
        } catch (const Standard_Failure&) {
        }
        if (s.IsNull()) {
            report(rep, LogLevel::Warning, std::string("Skipped a body without geometry: ") + ctx.bodyName(i));
            continue;
        }
        out.emplace_back(ctx.bodyName(i), s);
    }
    if (out.empty()) report(rep, LogLevel::Error, "Nothing to export: no visible bodies");
    return out;
}

// One body per solid of what was read; faces that are not part of a solid are
// sewn together, and closed shells become solids.
int addBodies(const TopoDS_Shape& root, const std::string& stem, IImportSink& sink, int count) {
    auto name = [&] { return stem + (count ? "_" + std::to_string(count + 1) : std::string()); };
    bool anySolid = false;
    for (TopExp_Explorer ex(root, TopAbs_SOLID); ex.More(); ex.Next()) {
        anySolid = true;
        if (sink.addBody(name().c_str(), brepText(ex.Current()).c_str())) ++count;
    }
    if (anySolid) return count;
    TopoDS_Shape shape = root;
    try {
        BRepBuilderAPI_Sewing sew(1e-3);
        bool faces = false;
        for (TopExp_Explorer ex(root, TopAbs_FACE); ex.More(); ex.Next()) {
            sew.Add(ex.Current());
            faces = true;
        }
        if (faces) {
            sew.Perform();
            shape = sew.SewedShape();
            // Closed shells: solids.
            BRep_Builder bb;
            TopoDS_Compound parts;
            bb.MakeCompound(parts);
            bool any = false;
            for (TopExp_Explorer ex(shape, TopAbs_SHELL); ex.More(); ex.Next()) {
                const TopoDS_Shell sh = TopoDS::Shell(ex.Current());
                TopoDS_Shape part = sh;
                if (BRep_Tool::IsClosed(sh)) {
                    BRepBuilderAPI_MakeSolid ms(sh);
                    if (ms.IsDone() && BRepCheck_Analyzer(ms.Solid()).IsValid()) part = ms.Solid();
                }
                bb.Add(parts, part);
                any = true;
            }
            if (any) shape = parts;
        }
    } catch (const Standard_Failure&) {
        shape = root;
    }
    if (sink.addBody(name().c_str(), brepText(shape).c_str())) ++count;
    return count;
}

class StepExporter final : public IExporter {
public:
    const char* id() const override { return "org.modeler.step"; }
    const char* displayName() const override { return "STEP (ISO 10303, AP214)"; }
    const char* fileExtensions() const override { return "step;stp"; }

    bool exportFile(const char* path, IExportContext& ctx, const char*, IReporter& rep) override {
        const auto shapes = visibleShapes(ctx, rep);
        if (shapes.empty()) return false;
        STEPControl_Writer writer;
        Interface_Static::SetCVal("write.step.unit", "MM");
        Interface_Static::SetCVal("write.step.schema", "AP214IS");
        for (const auto& [name, s] : shapes)
            if (writer.Transfer(s, STEPControl_AsIs) != IFSelect_RetDone) {
                report(rep, LogLevel::Error, "Could not convert body: " + name);
                return false;
            }
        if (writer.Write(nativePath(path).c_str()) != IFSelect_RetDone) {
            report(rep, LogLevel::Error, "Could not write the STEP file");
            return false;
        }
        report(rep, LogLevel::Info, "Exported " + std::to_string(shapes.size()) + " bodies");
        return true;
    }
};

class StepImporter final : public IImporter {
public:
    const char* id() const override { return "org.modeler.step"; }
    const char* displayName() const override { return "STEP (ISO 10303)"; }
    const char* fileExtensions() const override { return "step;stp"; }

    bool importFile(const char* path, IImportSink& sink, const char*, IReporter& rep) override {
        STEPControl_Reader reader;
        Interface_Static::SetCVal("xstep.cascade.unit", "MM");
        if (reader.ReadFile(nativePath(path).c_str()) != IFSelect_RetDone) {
            report(rep, LogLevel::Error, "Not a readable STEP file");
            return false;
        }
        reader.TransferRoots();
        int count = 0;
        for (int i = 1; i <= reader.NbShapes(); ++i)
            if (!reader.Shape(i).IsNull()) count = addBodies(reader.Shape(i), stemOf(path), sink, count);
        if (count == 0) {
            report(rep, LogLevel::Error, "The file contains no geometry");
            return false;
        }
        report(rep, LogLevel::Info, "Imported " + std::to_string(count) + " bodies");
        return true;
    }
};

class IgesExporter final : public IExporter {
public:
    const char* id() const override { return "org.modeler.iges"; }
    const char* displayName() const override { return "IGES"; }
    const char* fileExtensions() const override { return "igs;iges"; }

    bool exportFile(const char* path, IExportContext& ctx, const char*, IReporter& rep) override {
        const auto shapes = visibleShapes(ctx, rep);
        if (shapes.empty()) return false;
        IGESControl_Controller::Init();
        IGESControl_Writer writer("MM", 1);  // 1: faces as B-rep solids (type 186)
        for (const auto& [name, s] : shapes)
            if (!writer.AddShape(s)) report(rep, LogLevel::Warning, "Could not convert body: " + name);
        writer.ComputeModel();
        if (!writer.Write(nativePath(path).c_str())) {
            report(rep, LogLevel::Error, "Could not write the IGES file");
            return false;
        }
        report(rep, LogLevel::Info, "Exported " + std::to_string(shapes.size()) + " bodies");
        return true;
    }
};

class IgesImporter final : public IImporter {
public:
    const char* id() const override { return "org.modeler.iges"; }
    const char* displayName() const override { return "IGES"; }
    const char* fileExtensions() const override { return "igs;iges"; }

    bool importFile(const char* path, IImportSink& sink, const char*, IReporter& rep) override {
        IGESControl_Controller::Init();
        IGESControl_Reader reader;
        Interface_Static::SetCVal("xstep.cascade.unit", "MM");
        if (reader.ReadFile(nativePath(path).c_str()) != IFSelect_RetDone) {
            report(rep, LogLevel::Error, "Not a readable IGES file");
            return false;
        }
        reader.TransferRoots();
        const TopoDS_Shape s = reader.OneShape();
        const int count = s.IsNull() ? 0 : addBodies(s, stemOf(path), sink, 0);
        if (count == 0) {
            report(rep, LogLevel::Error, "The file contains no geometry");
            return false;
        }
        report(rep, LogLevel::Info, "Imported " + std::to_string(count) + " bodies");
        return true;
    }
};

class BrepExporter final : public IExporter {
public:
    const char* id() const override { return "org.modeler.brep"; }
    const char* displayName() const override { return "OpenCascade BREP"; }
    const char* fileExtensions() const override { return "brep"; }

    bool exportFile(const char* path, IExportContext& ctx, const char*, IReporter& rep) override {
        const auto shapes = visibleShapes(ctx, rep);
        if (shapes.empty()) return false;
        BRep_Builder bb;
        TopoDS_Compound c;
        bb.MakeCompound(c);
        for (const auto& [name, s] : shapes) bb.Add(c, s);
        std::ofstream f(pathOf(path), std::ios::binary | std::ios::trunc);
        if (!f) {
            report(rep, LogLevel::Error, "Cannot open output file for writing");
            return false;
        }
        f << brepText(c);
        return static_cast<bool>(f);
    }
};

class BrepImporter final : public IImporter {
public:
    const char* id() const override { return "org.modeler.brep"; }
    const char* displayName() const override { return "OpenCascade BREP"; }
    const char* fileExtensions() const override { return "brep;brp"; }

    bool importFile(const char* path, IImportSink& sink, const char*, IReporter& rep) override {
        std::string data;
        if (!readFile(path, data)) {
            report(rep, LogLevel::Error, "Cannot read the file");
            return false;
        }
        TopoDS_Shape s;
        try {
            s = readBrepText(data.c_str());
        } catch (const Standard_Failure&) {
        }
        const int count = s.IsNull() ? 0 : addBodies(s, stemOf(path), sink, 0);
        if (count == 0) {
            report(rep, LogLevel::Error, "Not a readable BREP file");
            return false;
        }
        return true;
    }
};

StepExporter g_stepOut;
StepImporter g_stepIn;
IgesExporter g_igesOut;
IgesImporter g_igesIn;
BrepExporter g_brepOut;
BrepImporter g_brepIn;

}  // namespace

std::vector<IExporter*> cadExporters() { return {&g_stepOut, &g_igesOut, &g_brepOut}; }
std::vector<IImporter*> cadImporters() { return {&g_stepIn, &g_igesIn, &g_brepIn}; }

}  // namespace formats
