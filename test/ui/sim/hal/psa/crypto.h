#pragma once
#include <cstddef>
#include <cstdint>
typedef int psa_algorithm_t; struct psa_hash_operation_t { int x; };
#define PSA_HASH_OPERATION_INIT {0}
#define PSA_SUCCESS 0
#define PSA_ALG_SHA_1 1
#define PSA_ALG_SHA_256 2
inline int psa_crypto_init(){return 0;} inline int psa_hash_abort(psa_hash_operation_t*){return 0;}
inline int psa_hash_setup(psa_hash_operation_t*,int){return 0;} inline int psa_hash_update(psa_hash_operation_t*,const uint8_t*,size_t){return 0;}
inline int psa_hash_finish(psa_hash_operation_t*,uint8_t*,size_t,size_t*l){*l=0;return -1;}
