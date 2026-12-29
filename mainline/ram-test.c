#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
int main(void) {
 const size_t count = (96ul<<20)/sizeof(uint64_t);
 volatile uint64_t *a=malloc(count*sizeof(*a));
 if(!a) return 2;
 for (unsigned pass=0; pass<4; pass++){
  uint64_t m=pass==0?0:pass==1?UINT64_MAX:pass==2?0x5555555555555555ULL:0xaaaaaaaaaaaaaaaaULL;
  for (size_t i=0;i<count;i++) a[i]=m^(i*0x9e3779b97f4a7c15ULL);
  for (size_t i=0;i<count;i++) if (a[i]!=(m^(i*0x9e3779b97f4a7c15ULL))) {fprintf(stderr,"mismatch at %zu\n",i);return 1;}
  printf("96 MiB pass %u OK\n",pass+1);
 }
 free((void*)a);
 return 0;
}
