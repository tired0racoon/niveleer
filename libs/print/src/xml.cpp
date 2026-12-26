// SPDX-License-Identifier: MIT
#include "xml.h"

#include "util.h"

#include <stdexcept>
#include <vector>

namespace modeler::print::xml {

namespace {

bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

std::string localName(std::string_view n) {
    const auto colon = n.find(':');
    // Keep "xml:lang" and "xmlns:x" recognisable.
    if (colon == std::string_view::npos || n.substr(0, 3) == "xml") return std::string(n);
    return std::string(n.substr(colon + 1));
}

}  // namespace

void scan(std::string_view doc, const std::function<void(const Tag&)>& fn) {
    std::size_t i = 0;
    const std::size_t n = doc.size();
    while (i < n) {
        const std::size_t lt = doc.find('<', i);
        if (lt == std::string_view::npos) break;
        i = lt + 1;
        if (i >= n) throw std::runtime_error("XML: unexpected end");
        if (doc.compare(i, 3, "!--") == 0) {
            const std::size_t end = doc.find("-->", i);
            if (end == std::string_view::npos) throw std::runtime_error("XML: unterminated comment");
            i = end + 3;
            continue;
        }
        if (doc.compare(i, 8, "![CDATA[") == 0) {
            const std::size_t end = doc.find("]]>", i);
            if (end == std::string_view::npos) throw std::runtime_error("XML: unterminated CDATA");
            i = end + 3;
            continue;
        }
        if (doc[i] == '?' || doc[i] == '!') {
            const std::size_t end = doc.find('>', i);
            if (end == std::string_view::npos) throw std::runtime_error("XML: unterminated declaration");
            i = end + 1;
            continue;
        }
        Tag tag;
        if (doc[i] == '/') {
            tag.closing = true;
            ++i;
        }
        const std::size_t ns = i;
        while (i < n && !space(doc[i]) && doc[i] != '>' && doc[i] != '/') ++i;
        if (i == ns) throw std::runtime_error("XML: tag without a name");
        tag.name = localName(doc.substr(ns, i - ns));
        // Attributes.
        while (true) {
            while (i < n && space(doc[i])) ++i;
            if (i >= n) throw std::runtime_error("XML: unterminated tag <" + tag.name + ">");
            if (doc[i] == '>') {
                ++i;
                break;
            }
            if (doc[i] == '/') {
                if (i + 1 >= n || doc[i + 1] != '>') throw std::runtime_error("XML: bad empty tag <" + tag.name + ">");
                tag.selfClosing = true;
                i += 2;
                break;
            }
            const std::size_t as = i;
            while (i < n && !space(doc[i]) && doc[i] != '=' && doc[i] != '>' && doc[i] != '/') ++i;
            const std::string key = localName(doc.substr(as, i - as));
            while (i < n && space(doc[i])) ++i;
            if (i >= n || doc[i] != '=') throw std::runtime_error("XML: attribute '" + key + "' without a value");
            ++i;
            while (i < n && space(doc[i])) ++i;
            if (i >= n || (doc[i] != '"' && doc[i] != '\'')) throw std::runtime_error("XML: unquoted attribute '" + key + "'");
            const char q = doc[i++];
            const std::size_t ve = doc.find(q, i);
            if (ve == std::string_view::npos) throw std::runtime_error("XML: unterminated attribute '" + key + "'");
            const std::string value(doc.substr(i, ve - i));
            if (value.find('<') != std::string::npos) throw std::runtime_error("XML: '<' in attribute '" + key + "'");
            if (tag.closing) throw std::runtime_error("XML: attribute in a closing tag");
            if (!tag.attributes.emplace(key, util::xmlUnescape(value)).second)
                throw std::runtime_error("XML: duplicate attribute '" + key + "'");
            i = ve + 1;
        }
        const std::size_t next = doc.find('<', i);
        tag.text = util::xmlUnescape(std::string(doc.substr(i, (next == std::string_view::npos ? n : next) - i)));
        fn(tag);
    }
}

bool wellFormed(std::string_view doc, std::string* error) {
    try {
        std::vector<std::string> stack;
        int roots = 0;
        scan(doc, [&](const Tag& t) {
            if (t.closing) {
                if (stack.empty() || stack.back() != t.name) throw std::runtime_error("XML: unexpected </" + t.name + ">");
                stack.pop_back();
                return;
            }
            if (stack.empty() && ++roots > 1) throw std::runtime_error("XML: more than one root element");
            if (!t.selfClosing) stack.push_back(t.name);
        });
        if (!stack.empty()) throw std::runtime_error("XML: <" + stack.back() + "> is not closed");
        if (roots != 1) throw std::runtime_error("XML: no root element");
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

}  // namespace modeler::print::xml
