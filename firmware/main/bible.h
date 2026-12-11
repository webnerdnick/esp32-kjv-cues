#pragma once

#include "kjv/bible_data.h"

// Memory-map the "bible" partition and validate it (magic, version, CRC).
// Returns null if it's missing or corrupt — flash it with `idf.py bible-flash`.
const kjv::BibleData *bible_open();
