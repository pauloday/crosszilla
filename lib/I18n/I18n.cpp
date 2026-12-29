#include "I18n.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>

#include "I18nStrings.h"
#if I18N_COMPRESSED_LANGUAGES
#include <InflateStream.h>
#include <Logging.h>
#include <PsramAlloc.h>
#endif

using namespace i18n_strings;

#if I18N_COMPRESSED_LANGUAGES
namespace {
constexpr size_t OFFSETS_BYTES = STRING_COUNT * sizeof(uint16_t);

// A language's offset table and strings, unpacked to PSRAM (up to 24 KB) the first time it is chosen. Never freed:
// screens keep the pointers tr() returned, so they must stay valid after a language change. Null when there is
// nothing to unpack or no room; the text is then English.
const uint8_t* unpackedLanguage(const Language lang) {
  static const uint8_t* unpacked[static_cast<size_t>(Language::_COUNT)] = {};
  const auto index = static_cast<size_t>(lang);
  const PackedLanguage& packed = PACKED_LANGUAGES[index];
  if (unpacked[index] || !packed.deflated) return unpacked[index];

  auto* buffer = static_cast<uint8_t*>(psram::alloc(packed.size));
  InflateStream inflate;
  if (!buffer || !inflate.init(false)) {
    LOG_ERR("I18N", "OOM: %s (%u bytes)", LANGUAGE_CODES[index], packed.size);
    free(buffer);
    return nullptr;
  }
  inflate.setSource(packed.deflated, packed.deflatedSize);
  if (!inflate.read(buffer, packed.size)) {
    LOG_ERR("I18N", "Unpacking %s failed", LANGUAGE_CODES[index]);
    free(buffer);
    return nullptr;
  }
  unpacked[index] = buffer;
  return buffer;
}
}  // namespace
#endif

I18n& I18n::getInstance() {
  static I18n instance;
  return instance;
}

const char* I18n::get(StrId id) const {
  const StrId* const end = STRING_IDS + STRING_COUNT;
  const StrId* const found = std::lower_bound(STRING_IDS, end, id);
  if (found == end || *found != id) {
    return "???";
  }
  const uint16_t index = STRING_INDEXES[found - STRING_IDS];

#if I18N_COMPRESSED_LANGUAGES
  LangStrings lang = getLanguageStrings(Language::EN);
  if (const uint8_t* unpacked = _unpacked.load(std::memory_order_acquire)) {
    lang = {reinterpret_cast<const char*>(unpacked + OFFSETS_BYTES), reinterpret_cast<const uint16_t*>(unpacked)};
  }
#else
  // Use generated helper function - no hardcoded switch needed!
  const LangStrings lang = getLanguageStrings(_language);
#endif

  // If bit 15 of the offset is set, apply the offset to the English lookup table
  const uint16_t off = lang.offsets[index];
  if (off & 0x8000) return STRINGS_EN_DATA + (off & 0x7FFF);
  return lang.data + off;
}

void I18n::setLanguage(Language lang) {
  if (lang >= Language::_COUNT) {
    return;
  }
#if I18N_COMPRESSED_LANGUAGES
  _unpacked.store(unpackedLanguage(lang), std::memory_order_release);
#endif
  _language = lang;
}

const char* I18n::getLanguageName(Language lang) const {
  const auto index = static_cast<size_t>(lang);
  if (index >= static_cast<size_t>(Language::_COUNT)) {
    return "???";
  }
  return LANGUAGE_NAMES[index];
}

Language I18n::languageFromCode(const char* code) {
  for (uint8_t i = 0; i < getLanguageCount(); i++) {
    if (strcmp(code, LANGUAGE_CODES[i]) == 0) return static_cast<Language>(i);
  }
  return Language::EN;
}
