#pragma once
#include <clap/clap.h>

#ifdef __cplusplus
extern "C" {
#endif

bool aethel_formel_fx_init(const char *plugin_path);
void aethel_formel_fx_deinit(void);
const void *aethel_formel_fx_get_factory(const char *factory_id);

#ifdef __cplusplus
}
#endif
