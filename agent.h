#ifndef TURBO_AGENT_H
#define TURBO_AGENT_H
#include <stddef.h>
#include "cJSON.h"
int init_key(void);
int save_key(void);
char *machine_profile(int refresh);
char *project_memory(void);
char *remember(const char *note);
extern int assume_yes;
void show(const char *str);
int approve_edit(const char *path,const char *before,const char *after);
int approve(const char *action,const char *detail);
char *process(const char *const argv[],const char *input,int timeout,size_t limit,int *status);
cJSON *chat(cJSON *request);
cJSON *tool_specs(void);
char *run_tool(const char *name,cJSON *args);
#endif
