#pragma once

// Runs the suggestion engine (kjv_core) on its own task. Soniox segments are
// queued in; the UI polls the resulting list. With an Anthropic key and the
// setting on, Claude requests run on a second task so spoken references
// stay instant.

#include <cstdint>
#include <string>
#include <vector>

#include "kjv/bible_data.h"

struct ShownSuggestion {
    int id;
    std::string label;        // "1 Corinthians 13:4-7"
    std::string short_label;  // "1 Cor 13:4-7"
    std::string text;    // verse text
    std::string source;  // "mentioned" / "claude" / "topic" / "search"
    std::string reason;  // "Mentioned" / Claude's reason / topic label / "Shared words"
};

// Start the engine task. `data` must outlive it. An empty key means no Claude.
void suggest_start(const kjv::BibleData &data, const std::string &anthropic_key);

enum class ClaudeState { NoKey, Off, On, KeyRejected };
ClaudeState suggest_claude_state();
// The settings switch (saved). Turning it on after a rejected key tries again.
void suggest_set_claude(bool on);

// Queue a committed transcript segment (any task). Dropped if not started.
void suggest_feed(const std::string &segment);

// Suggestions so far, newest first (at most 30). `version` changes whenever
// the list does.
struct SuggestSnapshot {
    std::vector<ShownSuggestion> items;
    uint32_t version = 0;
};
uint32_t suggest_version();
SuggestSnapshot suggest_get();
