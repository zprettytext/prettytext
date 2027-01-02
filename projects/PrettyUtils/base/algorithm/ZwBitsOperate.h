#ifndef __ZWBITSOPERATE_12233443_H__
#define __ZWBITSOPERATE_12233443_H__

unsigned long GetBits (unsigned char *buf, int byte_offset, int startbit, int bitlen);
/*
  -- get bits out of buffer  (max 48 bit)
  -- extended bitrange, so it's slower
  -- return: value
 */

long long GetBits48 (unsigned char *buf, int byte_offset, int startbit, int bitlen);

/*
  -- get bits out of buffer   (max 64 bit)
  -- extended bitrange, so it's slower 
  -- return: value
 */

unsigned long long GetBits64 (unsigned char *buf, int byte_offset, int startbit, int bitlen);



#endif