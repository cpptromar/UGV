#ifndef FIELD_STORAGE_H
#define FIELD_STORAGE_H
#include "baseline_manager.h"
typedef enum { STORAGE_EMPTY, STORAGE_VALID, STORAGE_INVALID } StorageStatus;
uint32_t field_board_identity(void);
StorageStatus field_load_reference(BaselineManager *baseline);
bool field_save_reference(const BaselineManager *baseline);
#endif
