// Consume only the final committed slot from the validated previous-run copy.
static unsigned saved_dbv(const char *s, size_t size, unsigned index) {
    char head[48];
    int n = snprintf(head, sizeof head, "#slot %u t=", index);
    if (n <= 0 || (size_t)n >= size || memcmp(head,s,(size_t)n)) return 0;
    const char *end=s+size;
    const char *line=s;
    while (line<end && *line) {
        const char *e=line;
        while (e<end && *e && *e!='\n') ++e;
        const char prefix[]="L st=4 req=";
        if ((size_t)(e-line)>sizeof prefix && !memcmp(line,prefix,sizeof prefix-1)) {
            if (e==end || *e!='\n') return 0;
            const char *p=line+sizeof prefix-1;
            if (*p<'0'||*p>'9') return 0;
            while(p<e && *p>='0'&& *p<='9') ++p;
            if(e-p<7 || memcmp(p," lvl=",5)) return 0;
            p+=5;
            unsigned v=0;
            while(p<e && *p>='0'&& *p<='9'){
                v=v*10+(unsigned)(*p++-'0');
                if(v>2047) return 0;
            }
            if(v<8 || p==e || *p!=' ') return 0;
            for(;e-p>=7;++p) if(!memcmp(p," err=0 ",7)) return v;
            return 0;
        }
        if (e==end || !*e) break;
        line=e+1;
    }
    return 0;
}
