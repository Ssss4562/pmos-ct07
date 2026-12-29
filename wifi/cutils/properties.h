#define PROPERTY_VALUE_MAX 92
static int property_get(const char *key,char *value,const char *fallback){
    const char *s = getenv(key);
    if (!s && !strcmp(key,"service.wcn.driver.ready") && access("/dev/stpwmt",F_OK)==0) s="yes";
    if (!s && !strcmp(key,"ro.build.type")) s="user";
    return snprintf(value,PROPERTY_VALUE_MAX,"%s",s?s:(fallback?fallback:""));
}
static int property_set(const char *key,const char *value){return setenv(key,value,1);}
