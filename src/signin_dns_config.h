#ifndef OPENPAK_SIGNIN_DNS_CONFIG_H
#define OPENPAK_SIGNIN_DNS_CONFIG_H
#include <stdint.h>
/* XNetConfigParams layout documented by Xbox360AutoDNS/xkelib.
 * Byte access avoids host endianness and packed-alignment assumptions. */
#define SIGNIN_CONFIG_BYTES 492
static inline uint32_t signin_read_be32(const uint8_t *p)
{ return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3]; }
static inline int signin_dns_config(uint8_t out[SIGNIN_CONFIG_BYTES], const uint8_t in[SIGNIN_CONFIG_BYTES])
{
 uint32_t flags = (uint32_t)in[0x4c]<<8 | in[0x4d];
 if (flags >= 0x1000 || signin_read_be32(in+0x168) > 30u*24*3600) return 0;
 for (unsigned i=0;i<SIGNIN_CONFIG_BYTES;i++) out[i]=in[i];
 /* Stock dash17559 FUN_922dfd78: explicit DNS sets wFlags bit3;
  * FUN_922dfca8 uses separate bit2 for static IP. Preserve that choice. */
 out[0x4d] |= 0x08;
 static const uint8_t resolver[4] = {145,241,228,207};
 for(unsigned i=0;i<8;i++) out[0x60+i]=resolver[i%4];
 return 1;
}
#endif
