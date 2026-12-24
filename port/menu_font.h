#pragma once

#include "retail_text.h"

class FileSystemBase;
void installMenuFont(FileSystemBase& assets);
// font::get_units_per_em 0x3b1ff0 / get_height 0x3b253c for the device font installMenuFont provides: the retail face's EM
// and ascender - descender (1000 and 1242 for GROBOLDpro). As in the original, every font name and its bold and italic
// flags get the same face (OG-714). False before installMenuFont.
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
