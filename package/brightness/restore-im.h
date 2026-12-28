// A compact independent field in each existing UFS snapshot. Verify slot
// number and complementary value, including after ring wrap or torn writes.
#pragma once
#include "restore.h"
#include "Brightness.h"
static unsigned soc_persisted(const char *s,size_t bytes,unsigned slot) {
    char head[48];
    int n=snprintf(head,sizeof head,"#slot %u t=",slot);
    if(n<=0 || (size_t)n>=bytes || memcmp(head,s,(size_t)n)) return 0;
    const char *end=s+bytes,*p=s+n;
    while(p<end && *p && *p!='\n') ++p;
    if(p==end || *p++!='\n') return 0;
    const char prefix[]="[brightness] user=";
    if((size_t)(end-p)<sizeof prefix || memcmp(p,prefix,sizeof prefix-1))
        return saved_dbv(s,bytes,slot);
    p+=sizeof prefix-1;
    unsigned numbers[2]={0,0};
    for(unsigned i=0;i<2;i++) {
        if(p==end || *p<'0' || *p>'9') return 0;
        while(p<end && *p>='0' && *p<='9') {
            numbers[i]=numbers[i]*10u+(unsigned)(*p++-'0');
            if(numbers[i]>2047) return 0;
        }
        if(p==end || *p++!=(i?' ':'/')) return 0;
    }
    if(end-p<4 || numbers[0]<8 || numbers[0]+numbers[1]!=2047) return 0;
    if(!memcmp(p,"v=1\n",4)) return socManual(numbers[0]);
    if(end-p>=10 && !memcmp(p,"v=3 a=1/0\n",10)) return numbers[0];
    if(end-p>=10 && !memcmp(p,"v=3 a=0/1\n",10)) return numbers[0]|SocOff;
    return !memcmp(p,"v=2\n",4) ? numbers[0]:0;
}
