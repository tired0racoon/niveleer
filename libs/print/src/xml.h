// A minimal XML tag scanner, enough to read 3MF model files and slicer
// configs (no DTDs, no entities beyond the predefined ones). Internal.
// SPDX-License-Identifier: MIT
#pragma once

#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace modeler::print::xml {

struct Tag {
    std::string name;  // local name (namespace prefix removed)
    std::map<std::string, std::string> attributes;  // local names, unescaped values
    bool closing = false;      // </name>
    bool selfClosing = false;  // <name/>
    std::string text;          // character data that follows the tag, unescaped
};

// Calls `fn` for every start, end and empty-element tag in order. Throws
// std::runtime_error on malformed markup.
void scan(std::string_view doc, const std::function<void(const Tag&)>& fn);

// True when the document's tags are balanced and properly nested.
bool wellFormed(std::string_view doc, std::string* error = nullptr);

}  // namespace modeler::print::xml
