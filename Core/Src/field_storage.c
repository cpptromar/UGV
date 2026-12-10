#include "main.h"
#include "field_storage.h"
#include <string.h>

/* Keep the application in the first 64 KiB. In dual-bank mode the
 * second 64 KiB starts at 0x08040000, not immediately after bank 1.
 * Write only an erased slot; do not erase flash while operating. */
static uint32_t reference_address(void)
{
    return (FLASH->OPTR & FLASH_OPTR_DBANK) != 0U ?
           UINT32_C(0x0804F000) : UINT32_C(0x0801F000);
}
#define RECORD_WORDS ((BASELINE_RECORD_BYTES + 7U) / 8U)

static bool correct_device(void)
{
    return *(const volatile uint16_t *)FLASHSIZE_BASE == 128U &&
           (SYSCFG->MEMRMP & SYSCFG_MEMRMP_FB_MODE) == 0U;
}

uint32_t field_board_identity(void)
{
    /* Board ID plus sensor-set revision. Recommission after replacing a sensor. */
    uint32_t id = HAL_GetUIDw0() ^ HAL_GetUIDw1() ^ HAL_GetUIDw2() ^ UINT32_C(0x50485801);
    return id == 0U ? 1U : id;
}

static bool empty_slot(void)
{
    if (!correct_device()) return false;
    const volatile uint32_t *words = (const volatile uint32_t *)(uintptr_t)reference_address();
    for (unsigned i = 0U; i < 2U * RECORD_WORDS; ++i)
        if (words[i] != UINT32_MAX) return false;
    return true;
}

StorageStatus field_load_reference(BaselineManager *baseline)
{
    if (!correct_device()) return STORAGE_INVALID;
    if (empty_slot()) return STORAGE_EMPTY;
    const uint8_t *record = (const uint8_t *)(uintptr_t)reference_address();
    return baseline_restore(baseline, record, BASELINE_RECORD_BYTES,
                            field_board_identity()) ? STORAGE_VALID : STORAGE_INVALID;
}

bool field_save_reference(const BaselineManager *baseline)
{
    uint8_t record[RECORD_WORDS * 8U];
    memset(record, 0xFF, sizeof(record));
    if (!empty_slot() || !baseline_encode(baseline, record, BASELINE_RECORD_BYTES))
        return false;
    if (HAL_FLASH_Unlock() != HAL_OK) return false;
    bool ok = true;
    /* CRC is near the end of the record. A partial write is not accepted. */
    for (unsigned i = 0U; i < RECORD_WORDS && ok; ++i)
    {
        uint64_t word;
        memcpy(&word, &record[i * 8U], sizeof(word));
        ok = HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD,
                               reference_address() + i * 8U, word) == HAL_OK;
    }
    if (HAL_FLASH_Lock() != HAL_OK) ok = false;
    return ok && memcmp((const void *)(uintptr_t)reference_address(), record,
                        BASELINE_RECORD_BYTES) == 0;
}
