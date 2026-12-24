#pragma once

#include <string.h>
#include <strings.h>

#include <string>

// Files no web request (file manager, WebDAV, plugin endpoints) or plugin
// manifest may read, list, write or delete: credential stores, and the podcast
// files that can hold a private feed address. Each entry is a prefix, so a
// store's temp/backup siblings and a folder's contents are covered too; "*"
// stands for one path component.
namespace protectedpaths {

inline constexpr const char* SENSITIVE_FILES[] = {
    // Passwords obfuscated with a device key: WifiCredentialStore, OpdsServerStore, KOReaderCredentialStore.
    "/.crosspoint/wifi.json",
    "/.crosspoint/opds.json",
    "/.crosspoint/koreader.json",
    // The access key of the library's repository (CardSync).
    "/.crosspoint/library_key.txt",
    // Podcast subscriptions: a feed's address, and an episode's, can carry a private token.
    "/podcasts/feeds.txt",
    "/podcasts/*/show.bin",
    "/podcasts/*/episodes.bin",
    // Audio logs: what was played.
    "/audio-log",
    "/audio-link",
    "/audio-trace",
};

enum class Match { None, Above, Covered };

// Whether canonical `path` is covered by `entry` (starts with it, any case:
// FAT names are case-insensitive), or is a folder `entry` lies inside.
inline Match matchEntry(const char* path, const char* entry) {
  const auto lower = [](const char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; };
  while (*entry) {
    if (!*path) return *entry == '/' ? Match::Above : Match::None;
    if (*entry == '*') {
      while (*path && *path != '/') path++;
      entry++;
      continue;
    }
    if (lower(*path) != lower(*entry)) return Match::None;
    path++;
    entry++;
  }
  return Match::Covered;
}

// SdFat also opens a name by its generated 8.3 alias (".crosspoint" is
// CROSSP~1), which no spelling check can map back to the long name.
inline bool isShortAlias(const char* first, const char* last) {
  const char* tilde = static_cast<const char*>(memchr(first, '~', static_cast<size_t>(last - first)));
  if (!tilde || tilde + 1 >= last || tilde[1] < '0' || tilde[1] > '9') return false;
  const char* dot = static_cast<const char*>(memchr(first, '.', static_cast<size_t>(last - first)));
  const size_t base = static_cast<size_t>((dot ? dot : last) - first);
  const size_t ext = dot ? static_cast<size_t>(last - dot - 1) : 0;
  return base <= 8 && ext <= 3;
}

// The path SdFat would open, in `canon` ("//", "/./" and ".." would otherwise
// dodge the prefix match while still opening the same file). False when a
// component is an 8.3 alias in a folder that holds a protected entry: it may
// be that entry.
inline bool canonicalise(const char* path, std::string& canon) {
  canon.clear();
  canon.reserve(strlen(path) + 1);
  for (const char* seg = path; *seg;) {
    while (*seg == '/') seg++;
    const char* end = strchr(seg, '/');
    const size_t len = end ? static_cast<size_t>(end - seg) : strlen(seg);
    if (len == 2 && seg[0] == '.' && seg[1] == '.') {
      const size_t slash = canon.rfind('/');
      canon.erase(slash == std::string::npos ? 0 : slash);
    } else {
      // SdFat skips leading spaces and drops trailing dots and spaces when it
      // opens a name, so compare the name it would actually open.
      const char* first = seg;
      const char* last = seg + len;
      while (first < last && *first == ' ') first++;
      while (last > first && (last[-1] == '.' || last[-1] == ' ')) last--;
      if (isShortAlias(first, last)) {
        for (const char* file : SENSITIVE_FILES) {
          if (matchEntry(canon.c_str(), file) != Match::None) return false;
        }
      }
      if (first < last) {
        canon += '/';
        canon.append(first, static_cast<size_t>(last - first));
      }
    }
    seg += len;
  }
  return true;
}

inline bool isSensitivePath(const char* path) {
  std::string canon;
  if (!canonicalise(path, canon)) return true;
  for (const char* file : SENSITIVE_FILES) {
    if (matchEntry(canon.c_str(), file) == Match::Covered) return true;
  }
  return false;
}

// A plugin-supplied path (web request or device.json): absolute, no parent
// refs, not a protected file.
inline bool isPluginPath(const std::string& p) {
  return p.size() > 1 && p[0] == '/' && p.find("..") == std::string::npos && !isSensitivePath(p.c_str());
}

}  // namespace protectedpaths
