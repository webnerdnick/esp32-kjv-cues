#pragma once

// Claude suggestions over the Messages API (port of src/suggest/claude.ts).
// Claude only proposes references; the engine checks each one against the
// on-device KJV and drops anything that isn't real, so the screen can never
// misquote scripture.

#include <string>
#include <vector>

#include "kjv/engine.h"

enum class ClaudeResult {
    Ok,           // picks may still be empty (nothing fit, or a refusal)
    KeyRejected,  // 401/403: stop asking until the key changes
    Failed,       // network, rate limit, overload, bad response
};

// Blocking: one request, up to ~30 s. Call from a task with a large stack.
ClaudeResult claude_suggest(const std::string &api_key, const kjv::ClaudeAsk &ask,
                            std::vector<kjv::ClaudePick> *picks);
