#pragma once
// Helpers shared by master and node for firmware updates.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "mbedtls/gcm.h"
#include "config.h"

// ---- AES-128-GCM for the WiFi credentials sent over ESP-NOW ----
inline bool linkCrypt(bool encrypt, const uint8_t iv[12], const uint8_t* in, size_t len,
                      uint8_t* out, uint8_t tag[16]) {
  static const uint8_t key[16] = LINK_KEY;
  mbedtls_gcm_context c;
  mbedtls_gcm_init(&c);
  int r = mbedtls_gcm_setkey(&c, MBEDTLS_CIPHER_ID_AES, key, 128);
  if (!r) {
    r = encrypt ? mbedtls_gcm_crypt_and_tag(&c, MBEDTLS_GCM_ENCRYPT, len, iv, 12, nullptr, 0, in, out, 16, tag)
                : mbedtls_gcm_auth_decrypt(&c, len, iv, 12, nullptr, 0, tag, 16, in, out);
  }
  mbedtls_gcm_free(&c);
  return r == 0;
}

// ---- Firmware role check ----
// Each firmware embeds "DMXROLE=<ROLE>\x01". An upload is accepted only if the
// stream contains the tag for the receiving board's own role, so a node image
// can't be flashed onto the master or the other way round.
// The pattern is assembled at runtime so the scanner itself never contains the
// other role's full tag.
// --gc-sections would drop an unreferenced array, so call KEEP_ROLE_TAG() in setup().
#define ROLE_TAG_DEFINE(role) \
  __attribute__((used)) static const char ROLE_TAG[] = "DMXROLE=" role "\x01"
#define KEEP_ROLE_TAG() __asm__ volatile("" ::"r"(ROLE_TAG))

class RoleScan {
 public:
  void begin(const char* role) {
    n_ = snprintf(pat_, sizeof(pat_), "%s=%s%c", "DMXROLE", role, 1);
    fail_[0] = 0;
    for (int i = 1, k = 0; i < n_; i++) {      // KMP failure table
      while (k && pat_[i] != pat_[k]) k = fail_[k - 1];
      if (pat_[i] == pat_[k]) k++;
      fail_[i] = k;
    }
    st_ = 0;
    found_ = false;
  }
  void feed(const uint8_t* d, size_t len) {
    for (size_t i = 0; i < len && !found_; i++) {
      char c = (char)d[i];
      while (st_ && c != pat_[st_]) st_ = fail_[st_ - 1];
      if (c == pat_[st_]) st_++;
      if (st_ == n_) found_ = true;
    }
  }
  bool found() const { return found_; }

 private:
  char pat_[24];
  int fail_[24];
  int n_ = 0, st_ = 0;
  bool found_ = false;
};
