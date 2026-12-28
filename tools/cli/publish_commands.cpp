// Publishing on 3D model catalogues (libs/publish): listing metadata in the
// document, checks against a site's rules and the upload package. Nothing is
// uploaded: the package is for filling the site's form by hand.
//
//   niveleer-cli publish targets
//   niveleer-cli publish licenses
//   niveleer-cli publish info  <doc>
//   niveleer-cli publish set   <doc> <key>=<value>...      e.g. license=CC-BY-4.0 "tags=hook, wall" print.infill=20
//   niveleer-cli publish provenance <doc> [add <key>=<value>... | remove <n> | clear]
//   niveleer-cli publish check <doc> --target <id> [--images <dir>]
//   niveleer-cli publish build <doc> --target <id> --out <dir> [--zip] [--images <dir>] [--no-renders]
//
// Images in --images: file names starting with "cover", "photo", "orientation"
// or "turntable" get that kind, the others are views. Without images the build
// draws studio views (iso cover, front, top, right).
// Output is JSON on stdout (--format pretty indents it). Exit 0 ok, 1 usage,
// 2 document error or a check (or a build) whose report has errors, 3 the
// package could not be written. A build with errors still writes its files.
// SPDX-License-Identifier: MIT
#include "cli_command.h"

#include "modeler/io/mdl.h"
#include "modeler/publish/publish.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <memory>

namespace fs = std::filesystem;
using namespace modeler;
using publish::Json;

namespace {

fs::path utf8Path(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string show(const fs::path& p) {
    const auto s = p.u8string();
    return {s.begin(), s.end()};
}

void print(const cli::CliContext& ctx, const Json& j) {
    std::cout << (ctx.format == "pretty" ? j.dump(2) : j.dump()) << "\n";
}

void saveAny(const core::Document& doc, const fs::path& path) {
    if (path.extension() == ".json") {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f << doc.toJson().dump(2) << "\n";
        if (!f) throw std::runtime_error("Cannot write " + show(path));
    } else {
        io::saveDocument(doc, path);
    }
}

struct Loaded {
    fs::path path;
    core::Document doc;
    features::FeatureRegistry registry = features::FeatureRegistry::withBuiltins();
    std::unique_ptr<features::Model> model;
};

std::unique_ptr<Loaded> load(const std::string& file) {
    auto l = std::make_unique<Loaded>();
    l->path = utf8Path(file);
    for (auto fn : cli::featureRegistrars()) fn(l->registry);
    l->doc = io::loadDocument(l->path);
    l->model = std::make_unique<features::Model>(l->doc, l->registry);
    l->model->recompute();
    return l;
}

// Value of "--name <value>" among the arguments, empty when absent.
std::string option(const std::vector<std::string>& args, const char* name) {
    for (std::size_t i = 0; i + 1 < args.size(); ++i)
        if (args[i] == name) return args[i + 1];
    return {};
}
bool hasFlag(const std::vector<std::string>& args, const char* name) {
    return std::find(args.begin(), args.end(), name) != args.end();
}

std::vector<publish::ImageInput> imagesFrom(const std::string& dir) {
    std::vector<publish::ImageInput> out;
    if (dir.empty()) return out;
    const fs::path d = utf8Path(dir);
    if (!fs::is_directory(d)) throw std::runtime_error("No folder " + dir);
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(d))
        if (e.is_regular_file()) {
            std::string ext = show(e.path().extension());
            for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp") files.push_back(e.path());
        }
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
        std::string name = show(f.filename());
        for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        publish::ImageInput im;
        im.path = f;
        for (const auto& kind : publish::imageKinds())
            if (name.find(kind) != std::string::npos) {
                im.kind = kind;
                break;
            }
        out.push_back(im);
    }
    return out;
}

publish::StepWriter stepWriter(pluginhost::PluginManager& plugins) {
    sdk::IExporter* exporter = plugins.findExporter(".step");
    if (!exporter) return {};
    return [exporter](const std::vector<kernel::Body>& bodies, const std::string& title, const fs::path& path) {
        std::vector<pluginhost::ExportMessage> messages;
        const bool ok = pluginhost::exportBodies(*exporter, bodies, title, path, "{}", messages);
        std::string text;
        for (const auto& m : messages) text += (text.empty() ? "" : "; ") + m.text;
        return ok ? std::string() : (text.empty() ? std::string("export failed") : text);
    };
}

const publish::Target* targetOrThrow(const std::vector<std::string>& args) {
    const std::string id = option(args, "--target");
    const std::string tid = id.empty() ? std::string("generic") : id;
    const publish::Target* t = publish::findBuiltinTarget(tid);
    if (!t) throw std::runtime_error("Unknown target '" + tid + "'; see: niveleer-cli publish targets");
    return t;
}

Json listTargets() {
    Json list = Json::array();
    for (const auto& t : publish::builtinTargets()) {
        Json licenses = Json::object();
        for (const auto& [id, label] : t.licenseLabels) licenses[id] = label;
        list.push_back({{"id", t.id},
                        {"name", t.name},
                        {"uploadUrl", t.uploadUrl},
                        {"checked", t.checked},
                        {"files", t.files.include},
                        {"minImages", t.images.min},
                        {"minPhotos", t.images.minPhotos},
                        {"threeMfProfile", t.files.threeMfProfile},
                        {"licenses", licenses}});
    }
    return {{"targets", list}};
}

int runPublish(cli::CliContext& ctx) {
    const auto& a = ctx.args;
    if (a.size() < 2) return 1;
    const std::string sub = a[1];
    if (sub == "targets") {
        print(ctx, listTargets());
        return 0;
    }
    if (sub == "licenses" || sub == "licences") {
        Json list = Json::array();
        for (const auto& l : publish::licenses())
            list.push_back({{"id", l.id}, {"name", l.name}, {"url", l.url}, {"summary", l.summary},
                            {"commercial", l.commercial}, {"derivatives", l.derivatives},
                            {"shareAlike", l.shareAlike}, {"attribution", l.attribution}});
        Json sources = Json::array();
        for (const auto& s : publish::knownSources())
            sources.push_back({{"id", s.id}, {"name", s.name}, {"license", s.license}, {"terms", s.terms}});
        print(ctx, {{"licenses", list}, {"sources", sources}});
        return 0;
    }
    if (a.size() < 3) return 1;
    auto l = load(a[2]);
    auto& model = *l->model;

    if (sub == "info") {
        const auto listing = publish::readListing(l->doc);
        const auto filled = publish::withDefaults(listing, model, l->path);
        const auto facts = publish::modelFacts(model);
        Json bom = Json::array();
        for (const auto& b : publish::buildBom(model)) bom.push_back(publish::toJson(b));
        Json prov = Json::array();
        for (const auto& e : publish::readProvenance(l->doc)) prov.push_back(publish::toJson(e));
        print(ctx, {{"stored", publish::hasListing(l->doc)},
                    {"listing", publish::toJson(filled)},
                    {"facts", {{"size", {facts.sizeX, facts.sizeY, facts.sizeZ}}, {"volume", facts.volume},
                               {"bodies", facts.bodyCount}, {"names", facts.bodyNames}}},
                    {"bom", bom},
                    {"provenance", prov},
                    {"partsPackage", publish::partsPackageAvailable()}});
        return 0;
    }
    if (sub == "set") {
        if (a.size() < 4) return 1;
        // Start from the defaults, so a first "set" stores a complete listing.
        auto listing = publish::withDefaults(publish::readListing(l->doc), model, l->path);
        for (std::size_t i = 3; i < a.size(); ++i) {
            const auto eq = a[i].find('=');
            if (eq == std::string::npos) {
                std::cerr << "Expected <key>=<value>, got '" << a[i] << "'\n";
                return 1;
            }
            const std::string err = publish::setField(listing, a[i].substr(0, eq), a[i].substr(eq + 1));
            if (!err.empty()) {
                std::cerr << err << "\n";
                return 1;
            }
        }
        publish::writeListing(l->doc, listing);
        saveAny(l->doc, l->path);
        print(ctx, {{"saved", show(l->path)}, {"listing", publish::toJson(listing)}});
        return 0;
    }
    if (sub == "provenance") {
        auto entries = publish::readProvenance(l->doc);
        const std::string action = a.size() > 3 ? a[3] : std::string();
        if (action == "add") {
            publish::ProvenanceEntry e;
            Json j = Json::object();
            for (std::size_t i = 4; i < a.size(); ++i) {
                const auto eq = a[i].find('=');
                if (eq == std::string::npos) return 1;
                j[a[i].substr(0, eq)] = a[i].substr(eq + 1);
            }
            e = publish::provenanceFromJson(j);
            if (!e.license.empty()) {
                const auto* lic = publish::findLicense(e.license);
                if (lic) e.license = lic->id;
            }
            entries.push_back(e);
        } else if (action == "remove" && a.size() > 4) {
            const std::size_t n = static_cast<std::size_t>(std::stoul(a[4]));
            if (n >= entries.size()) throw std::runtime_error("No provenance entry " + a[4]);
            entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(n));
        } else if (action == "clear") {
            entries.clear();
        } else if (!action.empty()) {
            return 1;
        }
        if (!action.empty()) {
            publish::writeProvenance(l->doc, entries);
            saveAny(l->doc, l->path);
        }
        Json list = Json::array();
        for (const auto& e : entries) {
            Json j = publish::toJson(e);
            j["terms"] = publish::effectiveTerms(e).text;
            list.push_back(j);
        }
        print(ctx, {{"provenance", list}});
        return 0;
    }
    if (sub == "check") {
        const auto* target = targetOrThrow(a);
        const auto listing = publish::withDefaults(publish::readListing(l->doc), model, l->path);
        const auto images = imagesFrom(option(a, "--images"));
        publish::CheckOptions co;
        co.documentPath = l->path;
        const bool haveView = std::any_of(images.begin(), images.end(), [](const auto& im) { return im.kind != "photo"; });
        co.plannedRenders = haveView || hasFlag(a, "--no-renders") ? 0 : 4;
        co.stepAvailable = static_cast<bool>(stepWriter(ctx.plugins));
        const auto report = publish::checkListing(model, listing, *target, images, co);
        print(ctx, report.toJson());
        return report.ok() ? 0 : 2;
    }
    if (sub == "build") {
        const std::string out = option(a, "--out");
        if (out.empty()) return 1;
        publish::PackageOptions po;
        po.targetId = targetOrThrow(a)->id;
        po.outDir = utf8Path(out);
        po.documentPath = l->path;
        po.zip = hasFlag(a, "--zip");
        po.images = imagesFrom(option(a, "--images"));
        po.generateViews = !hasFlag(a, "--no-renders");
        po.stepWriter = stepWriter(ctx.plugins);
        const auto result = publish::buildPackage(model, po);
        print(ctx, result.toJson());
        if (!result.ok()) {
            std::cerr << result.error << "\n";
            return 3;
        }
        // Like "check": errors in the report exit with 2; the files stay for a look.
        return result.report.ok() ? 0 : 2;
    }
    return 1;
}

const cli::CliRegistrar regPublish{
    {"publish",
     "publish <targets|licenses|info|set|provenance|check|build> [<document>] [<key>=<value>...] [--target <id>] "
     "[--out <dir>] [--zip] [--images <dir>] [--no-renders]",
     &runPublish, false}};

}  // namespace
