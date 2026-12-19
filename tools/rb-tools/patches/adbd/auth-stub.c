/* RobustBoot: adbd without RSA auth (no OpenSSL). Every peer is accepted, as with ro.adb.secure=0. */
#include <stddef.h>
#include "sysdeps.h"
#include "adb.h"
#include "adb_auth.h"
void adb_auth_reload_keys(void) {}
int adb_auth_generate_token(void *token, size_t token_size) { (void)token; (void)token_size; return 0; }
int adb_auth_verify(void *token, void *sig, int siglen) { (void)token; (void)sig; (void)siglen; return 0; }
void adb_auth_confirm_key(unsigned char *key, size_t len, atransport *t) { (void)key; (void)len; (void)t; }
void adb_auth_init(void) {}
