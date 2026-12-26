/* time.h for the Cheetah build (QuickJS): the functions are in wb_qjs_compat.c */
#ifndef WB_TIME_H
#define WB_TIME_H
#include <tiny_all.h>
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; long tm_gmtoff; char *tm_zone; };
struct tm *localtime_r(const time_t *, struct tm *);
struct tm *gmtime_r(const time_t *, struct tm *);
time_t time(time_t *);
#endif
