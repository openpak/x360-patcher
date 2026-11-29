#ifndef OPENPAK_SIGNIN_PUBLICATION_H
#define OPENPAK_SIGNIN_PUBLICATION_H
#include <stdint.h>
typedef struct {
 volatile uint32_t *entry, *relay;
 uint32_t original[4], replacement[4], branch;
} SigninPublication;

/* Relays remain valid for interrupted callers, even after entry restoration.
 * Their owning module must stay loaded until reboot. */
static inline int signin_unpublish_pair(SigninPublication sites[2], int (*flush)(void))
{
 int restored = 1;
 for (unsigned i = 0; i < 2; i++) {
  uint32_t expected = sites[i].branch;
  int changed = __atomic_compare_exchange_n(sites[i].entry, &expected,
    sites[i].original[0], 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
  if (!changed && expected != sites[i].original[0]) restored = 0;
 }
 int synced = flush();
 return restored && synced;
}

static inline int signin_publish_pair(SigninPublication sites[2], int (*flush)(void))
{
 for (unsigned i = 0; i < 2; i++) {
  for (unsigned j = 0; j < 4; j++) {
   if (sites[i].entry[j] != sites[i].original[j] || sites[i].relay[j] != 0) return 0;
  }
 }
 for (unsigned i = 0; i < 2; i++) {
  for (unsigned j = 0; j < 4; j++) sites[i].relay[j] = sites[i].replacement[j];
 }
 __atomic_thread_fence(__ATOMIC_SEQ_CST);
 for (unsigned i = 0; i < 2; i++)
  for (unsigned j = 0; j < 4; j++)
   if (sites[i].relay[j] != sites[i].replacement[j]) return 0;
 if (!flush()) return 0;
 for (unsigned i = 0; i < 2; i++) {
  uint32_t expected = sites[i].original[0];
  if (!__atomic_compare_exchange_n(sites[i].entry, &expected, sites[i].branch,
       0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
   (void)signin_unpublish_pair(sites, flush); return 0;
  }
 }
 if (!flush()) { (void)signin_unpublish_pair(sites, flush); return 0; }
 return 1;
}
#endif
