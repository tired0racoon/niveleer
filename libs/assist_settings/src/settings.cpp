// SPDX-License-Identifier: MIT
#include "settings.h"

#include "modeler/mesh/color.h"

#include <algorithm>
#include <cctype>

namespace modeler::assist {

namespace settings {

std::string colorText(const Json& value) {
    const auto c = value.is_string() ? mesh::parseColor(value.get<std::string>()) : std::nullopt;
    if (!c) throw std::runtime_error("A colour is \"#rrggbb\" (or null to clear it), not " + value.dump());
    return mesh::formatColor(*c);
}

std::string oneOf(const std::string& what, const std::string& given, const std::vector<std::string>& known) {
    auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    for (const auto& k : known)
        if (lower(k) == lower(given)) return k;
    throw std::runtime_error("Unknown " + what + " '" + given + "'; use one of: " + joined(known));
}

}  // namespace settings

namespace {

using namespace settings;

class DesignSettings final : public Extension {
public:
    explicit DesignSettings(DesignSettingsHost host) : host_(std::move(host)) {}

    std::vector<std::string> ops() const override {
        return {"face", "print", "place", "arrange", "check_settings", "render", "publish"};
    }
    std::string run(const std::string& kind, const Json& op, OpContext& ctx) const override {
        if (kind == "face") return runFace(op, ctx);
        if (kind == "print") return runPrint(op, ctx, profiles());
        if (kind == "place") return runPlace(op, ctx, profiles());
        if (kind == "arrange") return runArrange(op, ctx, profiles());
        if (kind == "check_settings") return runCheckSettings(op, ctx);
        if (kind == "render") return runRender(op, ctx);
        return runPublish(op, ctx, path());
    }
    std::vector<std::string> bodyKeys() const override { return {"look", "color", "material"}; }
    std::string runBodyKey(const std::string& key, const Json& op, const std::vector<std::string>& bodies,
                           OpContext& ctx) const override {
        return bodyLook(key, op, bodies, ctx);
    }
    void describeBody(const core::Document& doc, const std::string& bodyId, Json& out) const override {
        describeLook(doc, bodyId, out);
        describePrintBody(doc, bodyId, out);
    }
    void describeDesign(const core::Document& doc, Json& out) const override {
        describePrint(doc, out);
        describeRender(doc, out);
        describePublish(doc, out);
    }
    std::vector<std::string> reports() const override { return {"print", "check", "render", "publish"}; }
    Json report(const std::string& about, const Json& args, const features::Model& model,
                const std::set<std::string>& hidden) const override {
        if (about == "print") return printReport(args, model, profiles());
        if (about == "check") return checkReport(args, model, hidden, profiles());
        if (about == "render") return renderReport(model);
        return publishReport(args, model, path());
    }

private:
    print::ProfileLibrary profiles() const {
        return host_.profiles ? host_.profiles() : print::ProfileLibrary::builtinPresets();
    }
    std::filesystem::path path() const { return host_.documentPath ? host_.documentPath() : std::filesystem::path(); }
    DesignSettingsHost host_;
};

}  // namespace

std::unique_ptr<Extension> makeDesignSettings(DesignSettingsHost host) {
    return std::make_unique<DesignSettings>(std::move(host));
}

}  // namespace modeler::assist
