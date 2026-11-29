#pragma once

#include "retail_text.h"

class FileSystemBase;
void installMenuFont(FileSystemBase& assets);
// font::get_units_per_em / get_height for the device fonts installMenuFont provides: a 1024-unit
// EM (the retail bitmap glyph provider's) and the face's ascent + descent in those units. False
// for other fonts or before installMenuFont.
bool retailMenuFontMetrics(const char* name, bool bold, bool italic, float* unitsPerEm, float* height);

class RetailCaptionFont {
public:
    RetailCaptionFont(FileSystemBase& assets, RetailLanguage language);
    ~RetailCaptionFont();
    RetailCaptionFont(const RetailCaptionFont&) = delete;
    RetailCaptionFont& operator=(const RetailCaptionFont&) = delete;

    const wchar_t* family() const { return resource ? face : nullptr; }

private:
    const wchar_t* face;
    void* resource;
};
