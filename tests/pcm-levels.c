#include <stdio.h>
#include <stdint.h>
#include <math.h>
int main(void){
 int16_t p[2];
 int n=0, j, cnt=0, mn[2]={32767,32767},mx[2]={-32768,-32768};
 double sum[2]={0},sq[2]={0};
 while(fread(p,sizeof(p),1,stdin)==1){
   if(++n<4800)continue;
   cnt++;
   for(j=0;j<2;j++){
    if(p[j]>mx[j])mx[j]=p[j];
    if(p[j]<mn[j])mn[j]=p[j];
    sum[j]+=p[j];sq[j]+=(double)p[j]*p[j];
   }
 }
 printf("frames=%d\n",n);
 if(cnt)for(j=0;j<2;j++)printf("channel=%d range=%d..%d ac_rms=%.2f\n",j,mn[j],mx[j],sqrt((sq[j]-sum[j]*sum[j]/cnt)/cnt));
 return n!=96000;
}
