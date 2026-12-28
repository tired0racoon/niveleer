// One maker per client; makeChatProtocol() picks. See chat.h.
// SPDX-License-Identifier: MIT
#pragma once

#include "modeler/assist/chat.h"

#include <map>

namespace modeler::assist {

std::unique_ptr<ChatProtocol> makeClaudeChat(ChatOptions options);
std::unique_ptr<ChatProtocol> makeAcpChat(ChatOptions options);
std::unique_ptr<ChatProtocol> makeCodexChat(ChatOptions options);

// `path` as the system sees it: absolute, with links followed. Empty when it cannot be told.
std::string resolvePath(const std::string& path, const std::string& dir);

}  // namespace modeler::assist
