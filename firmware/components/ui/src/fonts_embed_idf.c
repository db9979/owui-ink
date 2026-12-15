// Schriften aus EMBED_FILES (nur ESP-IDF)
#include <stddef.h>

extern const unsigned char _binary_Inter_Regular_ttf_start[];
extern const unsigned char _binary_Inter_Regular_ttf_end[];
extern const unsigned char _binary_Inter_SemiBold_ttf_start[];
extern const unsigned char _binary_Inter_SemiBold_ttf_end[];

extern const unsigned char _binary_NotoEmoji_Subset_ttf_start[];
extern const unsigned char _binary_NotoEmoji_Subset_ttf_end[];

const unsigned char* owui_font_regular(size_t* len) {
    *len = (size_t)(_binary_Inter_Regular_ttf_end - _binary_Inter_Regular_ttf_start);
    return _binary_Inter_Regular_ttf_start;
}
const unsigned char* owui_font_semibold(size_t* len) {
    *len = (size_t)(_binary_Inter_SemiBold_ttf_end - _binary_Inter_SemiBold_ttf_start);
    return _binary_Inter_SemiBold_ttf_start;
}
const unsigned char* owui_font_emoji(size_t* len) {
    *len = (size_t)(_binary_NotoEmoji_Subset_ttf_end - _binary_NotoEmoji_Subset_ttf_start);
    return _binary_NotoEmoji_Subset_ttf_start;
}
