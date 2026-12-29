#define ALOGI(...) do {fprintf(stderr,__VA_ARGS__);fputc('\n',stderr);}while(0)
#define ALOGE ALOGI
