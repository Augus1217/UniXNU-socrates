#include <cstdint>
#include <cassert>
#include <cstring>
#include <cstdio>
#include <map>
#include <string>
static unsigned mode=2;
static bool attachOK=true;
static unsigned allocated;
static bool PE_parse_boot_argn(const char *name,unsigned *v,unsigned len) {
    assert(!strcmp(name,"als") && len==sizeof(unsigned)); *v=mode;return true;
}
struct IOService {
    std::map<std::string,uint64_t> props;
    std::string name;
    bool active=false;
    IOService(){++allocated;}
    ~IOService(){--allocated;}
    bool init(){return true;}
    bool attach(IOService *){return attachOK;}
    void registerService(){active=true;}
    void release(){delete this;}
    void setName(const char *s){name=s;}
    bool setProperty(const char *,const char *){return true;}
    bool setProperty(const char *s,bool v){props[s]=v;return true;}
    bool setProperty(const char *s,uint64_t v,unsigned len){assert(len==32);props[s]=v;return true;}
};
#define OSTypeAlloc(T) new T
struct Driver:IOService {
    int32_t sample=-1;
    int32_t lightSample(){return sample;}
    #include "AlsService.inc"
};
int main(){
    Driver d;
    mode=0;d.publishAlsService();assert(!d.alsService);
    mode=2;attachOK=false;d.publishAlsService();assert(!d.alsService && allocated==1);
    attachOK=true;d.publishAlsService();d.publishAlsService();
    auto *s=d.alsService;
    assert(s && allocated==2 && s->active && s->name=="SocratesAmbientLight");
    assert(s->props.at("PrimaryUsagePage")==0xff00 && s->props.at("PrimaryUsage")==4);
    d.refreshAlsService();assert(!s->props.count("CurrentLux"));
    d.sample=0;d.refreshAlsService();assert(s->props.at("CurrentLux")==0);
    d.sample=17562;d.refreshAlsService();
    assert(s->props.at("SocratesMilliLux")==17562 && s->props.at("CurrentLux")==18);
    s->release();
    puts("PASS ALS publication, usage pair, failed attach, delayed sample, darkness and fresh mLux");
}
