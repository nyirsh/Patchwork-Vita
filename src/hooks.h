#ifndef PATCHWORK_HOOKS_H
#define PATCHWORK_HOOKS_H

#include <stdbool.h>
#include <taihen.h>
#include <string.h>
#include "config.h"


bool add_hooks(PatchworkConfig config);
void remove_hooks();

uint32_t network_encrypt(int a1,int a2,uint32_t *a3,uint32_t a4,uint8_t* networkKey,int a6);
void user_agent_swap(int* idkDude, char* userAgent);
uint32_t resource_check(int* csr, uint32_t size);
char *getHttpsUrl(int arg1);
char *getHttpUrl(int arg1);
char *getResourceUrl(char *out, char *hash);

#endif