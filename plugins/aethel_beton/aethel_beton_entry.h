#pragma once

#ifdef __cplusplus
extern "C" {
#endif

bool aethel_beton_init(const char *plugin_path);
void aethel_beton_deinit(void);
const void *aethel_beton_get_factory(const char *factory_id);

#ifdef __cplusplus
}
#endif
