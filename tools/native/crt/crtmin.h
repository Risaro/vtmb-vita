#pragma once
typedef unsigned int size_t; typedef int ptrdiff_t; typedef unsigned short wchar_vc6; typedef char *va_list; typedef long time_t; typedef int intptr_t;
#ifndef NULL
#define NULL 0
#endif
#define va_start(ap,v) (ap=(va_list)&v+((sizeof(v)+3)&~3))
#define va_arg(ap,t) (*(t*)((ap+=((sizeof(t)+3)&~3))-((sizeof(t)+3)&~3)))
#define va_end(ap) (ap=(va_list)0)
#define FLT_EPSILON 1.192092896e-07F
#define FLT_MAX 3.402823466e+38F
#define FLT_MIN 1.175494351e-38F
#define DBL_MAX 1.7976931348623158e+308
#define INT_MAX 2147483647
#define INT_MIN (-2147483647-1)
#define UINT_MAX 0xffffffffu
#define RAND_MAX 0x7fff
#define offsetof(s,m) ((size_t)&reinterpret_cast<const volatile char&>(((s*)0)->m))
extern "C" { typedef struct _iobuf FILE;
void *memcpy(void*,const void*,size_t);void *memset(void*,int,size_t);void *memmove(void*,const void*,size_t);int memcmp(const void*,const void*,size_t);
size_t strlen(const char*);char*strcpy(char*,const char*);char*strcat(char*,const char*);int strcmp(const char*,const char*);int strncmp(const char*,const char*,size_t);char*strncpy(char*,const char*,size_t);char*strncat(char*,const char*,size_t);
int _stricmp(const char*,const char*);int stricmp(const char*,const char*);int strcmpi(const char*,const char*);int _strnicmp(const char*,const char*,size_t);int strnicmp(const char*,const char*,size_t);char*strtok(char*,const char*);char*_strlwr(char*);char*strlwr(char*);char*_strupr(char*);char*_strdup(const char*);size_t strspn(const char*,const char*);size_t strcspn(const char*,const char*);
void*malloc(size_t);void free(void*);void*calloc(size_t,size_t);void*realloc(void*,size_t);int atoi(const char*);double atof(const char*);long atol(const char*);long strtol(const char*,char**,int);double strtod(const char*,char**);int rand(void);void srand(unsigned);int abs(int);long labs(long);void qsort(void*,size_t,size_t,int(__cdecl*)(const void*,const void*));void exit(int);char*itoa(int,char*,int);char*_itoa(int,char*,int);
int sprintf(char*,const char*,...);int _snprintf(char*,size_t,const char*,...);int printf(const char*,...);int sscanf(const char*,const char*,...);int vsprintf(char*,const char*,va_list);int _vsnprintf(char*,size_t,const char*,va_list);int fprintf(FILE*,const char*,...);FILE*fopen(const char*,const char*);int fclose(FILE*);
int isspace(int);int isdigit(int);int isalpha(int);int isalnum(int);int isupper(int);int islower(int);int ispunct(int);int isprint(int);int toupper(int);int tolower(int);time_t time(time_t*);
double sin(double);double cos(double);double tan(double);double sqrt(double);double fabs(double);double floor(double);double ceil(double);double atan(double);double atan2(double,double);double acos(double);double asin(double);double pow(double,double);double exp(double);double log(double);double log10(double);double fmod(double,double);double modf(double,double*);double ldexp(double,int);double frexp(double,int*);int _isnan(double);int _finite(double); }
extern "C++" { const char*strchr(const char*,int);const char*strrchr(const char*,int);const char*strstr(const char*,const char*);const char*strpbrk(const char*,const char*);
inline float fabsf(float x){return (float)fabs(x);}inline float sqrtf(float x){return (float)sqrt(x);}inline float sinf(float x){return (float)sin(x);}inline float cosf(float x){return (float)cos(x);}
#ifndef __PLACEMENT_NEW_INLINE
#define __PLACEMENT_NEW_INLINE
inline void*operator new(size_t,void*p){return p;}
#endif
}
