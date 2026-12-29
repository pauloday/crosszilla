#include "LanguageNames.h"

#include <I18nKeys.h>

namespace languagenames {

namespace {
struct EnglishName {
  Language language;
  const char* name;
};
constexpr EnglishName ENGLISH_LANGUAGE_NAMES[] = {
    {Language::AR, "Arabic"},     {Language::AZ, "Azerbaijani"}, {Language::BE, "Belarusian"},
    {Language::BG, "Bulgarian"},  {Language::BS, "Bosnian"},     {Language::CA, "Catalan"},
    {Language::CAV, "Valencian"}, {Language::CS, "Czech"},       {Language::DA, "Danish"},
    {Language::DE, "German"},     {Language::ES, "Spanish"},     {Language::FA, "Persian"},
    {Language::FI, "Finnish"},    {Language::FR, "French"},      {Language::HE, "Hebrew"},
    {Language::HU, "Hungarian"},  {Language::ID, "Indonesian"},  {Language::IT, "Italian"},
    {Language::KK, "Kazakh"},     {Language::LT, "Lithuanian"},  {Language::NB, "Norwegian"},
    {Language::NL, "Dutch"},      {Language::P2, "Portuguese (Portugal)"},{Language::PL, "Polish"},
    {Language::PT, "Portuguese (Brazil)"},{Language::RO, "Romanian"},    {Language::RU, "Russian"},
    {Language::SI, "Slovenian"},  {Language::SK, "Slovak"},      {Language::SV, "Swedish"},
    {Language::TR, "Turkish"},    {Language::UK, "Ukrainian"},   {Language::VI, "Vietnamese"},
};
}  // namespace

const char* english(const Language language) {
  for (const auto& entry : ENGLISH_LANGUAGE_NAMES) {
    if (entry.language == language) return entry.name;
  }
  return "";
}

const char* readable(const Language language) {
  const char* const name = english(language);
  return LANGUAGE_NAME_IN_UI_FONT[static_cast<uint8_t>(language)] || !name[0] ? I18N.getLanguageName(language) : name;
}

}  // namespace languagenames
