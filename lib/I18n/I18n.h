#pragma once

#include <atomic>
#include <cstdint>

#include "I18nKeys.h"
/**
 * Internationalization (i18n) system for CrossPoint Reader
 */

class I18n {
 public:
  static I18n& getInstance();

  // Disable copy
  I18n(const I18n&) = delete;
  I18n& operator=(const I18n&) = delete;

  // Get localized string by ID
  const char* get(StrId id) const;

  Language getLanguage() const { return _language; }
  void setLanguage(Language lang);
  const char* getLanguageName(Language lang) const;
  static Language languageFromCode(const char* code);

 private:
  I18n() : _language(Language::EN) {}

  Language _language;
  // The unpacked tables of _language where the build stores languages compressed (custom_i18n_compress);
  // null for English. One pointer, so a task reading text during a language change sees one language or the other.
  std::atomic<const uint8_t*> _unpacked{nullptr};
};

// Convenience macros
#define tr(id) I18n::getInstance().get(StrId::id)
#define I18N I18n::getInstance()
