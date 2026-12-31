#pragma once

#include <I18n.h>

namespace languagenames {

// The English name, for finding a language whose own name you cannot read. Left in English on purpose, so not in the
// translation files. Empty for English and Orangutan, whose own names already say it.
const char* english(Language language);

// The language's own name, or the English one where the UI font cannot draw it.
const char* readable(Language language);

}  // namespace languagenames
