#pragma once

#include "aes.h"

#include <openssl/sha.h>

// Host SHA-256, as in WolfsslCrypto.h. Protected-book keys still fail at the
// AES stubs in aes.h.
inline int wc_Sha256Hash(const byte *data, word32 len, byte *out) {
  SHA256(data, len, out);
  return 0;
}
