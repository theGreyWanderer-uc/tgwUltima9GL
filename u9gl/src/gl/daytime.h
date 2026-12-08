#ifndef U9GL_DAYTIME_H
#define U9GL_DAYTIME_H

#define U9DAY_SECONDS 86400

int u9daytime_read(int *seconds, int *day);

int u9daytime_set(int seconds);

int  u9daytime_hold(int seconds);
void u9daytime_free(void);
int  u9daytime_held(void);

void u9daytime_frame(void);

void u9daytime_command(const char *arg, void (*out)(const char *fmt, ...));

typedef struct {
    int   level;
    int   stormLeftS;
    float storm, strength, fogScale, fogDensity;
} U9Weather;
int  u9weather_read(U9Weather *w);
int  u9weather_calm(void);
void u9weather_hold(int on);
int  u9weather_held(void);
void u9weather_command(const char *arg, void (*out)(const char *fmt, ...));

#endif
