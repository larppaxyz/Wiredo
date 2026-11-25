#pragma once
#include "network.h"

// Called by the radio task. All state is scoped to one station association.
void hostNamesBegin(uint32_t ip,uint32_t mask,uint32_t primary,uint32_t secondary);
void hostNamesEnd();
void hostNamesQueue(uint32_t ip,uint32_t now,bool refresh);
void hostNamesTick(uint32_t now,uint32_t epoch,HostNameCallback callback);
bool hostNamesPending();
