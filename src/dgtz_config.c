/*
 * dgtz_config.c - configuração padrão, validação e programação da placa.
 */
#include <string.h>
#include "dgtz_internal.h"   /* antes de windows.h: os headers da CAEN incluem winsock2.h */
#include <windows.h>

/* Valores padrão: preset original do WaveDumpConfig_X742.txt. */
void dgtz_config_default(DgtzConfig *cfg)
{
    if (cfg == NULL)
        return;

    memset(cfg, 0, sizeof(*cfg));
    cfg->struct_size = (int32_t)sizeof(DgtzConfig);

    /* OPEN USB 0 0 */
    cfg->link_type = 0;
    cfg->link_num = 0;
    cfg->conet_node = 0;

    cfg->record_length = 1024;
    cfg->post_trigger_percent = 50;
    cfg->sampling_frequency = 0;            /* DRS4_FREQUENCY 0 = 5 GS/s */
    cfg->channel_mask = 0x00FF;             /* grupo 0 (canais 0..7) */
    cfg->max_events_per_transfer = 1023;

    /* GRP_CH_DC_OFFSET 3,0,0,0,0,0,0,0 */
    cfg->channel_dc_offset_percent[0] = 3.0f;

    /* [TR0]: DC_OFFSET 32768, TRIGGER_THRESHOLD 20934. PULSE_POLARITY NEGATIVE = borda de descida. */
    cfg->tr_trigger_enabled = 1;            /* FAST_TRIGGER ACQUISITION_ONLY */
    cfg->tr_digitize = 1;                   /* ENABLED_FAST_TRIGGER_DIGITIZING YES */
    cfg->trigger_falling_edge = 1;
    cfg->tr_threshold = 20934;
    cfg->tr_dc_offset = 32768;
}

DgtzStatus dgtz_validate_config(const DgtzConfig *cfg, char *error, int error_size)
{
    int i;
    int rl;

#define FAIL(text) do { strncpy(error, (text), (size_t)error_size - 1); error[error_size - 1] = '\0'; return DGTZ_ERR_INVALID_ARG; } while (0)

    if (cfg == NULL)
        FAIL("Configuration is NULL.");
    if (cfg->struct_size != (int32_t)sizeof(DgtzConfig))
        FAIL("Configuration struct size mismatch (call dgtz_config_default first).");
    if (cfg->link_type < 0 || cfg->link_type > 1)
        FAIL("link_type must be 0 (USB) or 1 (optical link).");

    rl = cfg->record_length;
    if (rl != 1024 && rl != 520 && rl != 256 && rl != 136)
        FAIL("record_length must be 1024, 520, 256 or 136.");
    if (cfg->post_trigger_percent < 0 || cfg->post_trigger_percent > 100)
        FAIL("post_trigger_percent must be between 0 and 100.");
    if (cfg->sampling_frequency < 0 || cfg->sampling_frequency > 3)
        FAIL("sampling_frequency must be 0 (5 GS/s), 1 (2.5 GS/s), 2 (1 GS/s) or 3 (0.75 GS/s).");
    if (cfg->channel_mask == 0 || (cfg->channel_mask & ~0xFFFFu) != 0)
        FAIL("channel_mask must select at least one channel and only bits 0..15.");
    if (cfg->max_events_per_transfer < 1 || cfg->max_events_per_transfer > 1023)
        FAIL("max_events_per_transfer must be between 1 and 1023.");

    for (i = 0; i < DGTZ_NUM_CHANNELS; i++) {
        if (!(cfg->channel_dc_offset_percent[i] >= -50.0f && cfg->channel_dc_offset_percent[i] <= 50.0f))
            FAIL("channel_dc_offset_percent must be between -50 and +50.");
    }

    if (!cfg->tr_trigger_enabled)
        FAIL("No trigger source: tr_trigger_enabled must be 1 (TR0 is the only supported trigger).");
    if (cfg->tr_threshold > 0xFFFFu || cfg->tr_dc_offset > 0xFFFFu)
        FAIL("tr_threshold and tr_dc_offset are 16-bit DAC values (0..65535).");

#undef FAIL
    return DGTZ_OK;
}

double dgtz_sample_rate_hz(int sampling_frequency)
{
    switch (sampling_frequency) {
    case 0:  return 5.0e9;
    case 1:  return 2.5e9;
    case 2:  return 1.0e9;
    default: return 750.0e6;
    }
}

/* Lê o registrador de falhas duas vezes (a primeira leitura limpa o estado anterior). */
DgtzStatus dgtz_check_board_failure(DgtzDevice *dev)
{
    uint32_t status = 0;

    if (CAEN_DGTZ_ReadRegister(dev->handle, 0x8104, &status) != CAEN_DGTZ_Success) {
        dgtz_set_error(dev, "Unable to read the board failure status.");
        return DGTZ_ERR_BOARD_FAILURE;
    }

    Sleep(200);

    if (CAEN_DGTZ_ReadRegister(dev->handle, 0x8104, &status) != CAEN_DGTZ_Success) {
        dgtz_set_error(dev, "Unable to read the board failure status.");
        return DGTZ_ERR_BOARD_FAILURE;
    }

    if (!(status & (1u << 7))) {
        dgtz_set_error(dev, "Board error detected: PLL not locked.");
        return DGTZ_ERR_BOARD_FAILURE;
    }
    return DGTZ_OK;
}

/* Executa uma chamada da biblioteca CAEN; na falha, registra qual foi e sai. */
#define DGTZ_CALL(call, what) \
    do { \
        CAEN_DGTZ_ErrorCode _ret = (call); \
        if (_ret != CAEN_DGTZ_Success) { \
            dgtz_set_error(dev, "%s failed (CAEN error code %d).", (what), (int)_ret); \
            return DGTZ_ERR_PROGRAM; \
        } \
    } while (0)

DgtzStatus dgtz_program_board(DgtzDevice *dev)
{
    const DgtzConfig *cfg = &dev->cfg;
    int handle = dev->handle;
    int g, j;
    uint32_t record_length = 0;

    DGTZ_CALL(CAEN_DGTZ_Reset(handle), "Reset");

    /* TR0: gravado nos dados e/ou usado como trigger. */
    DGTZ_CALL(CAEN_DGTZ_SetFastTriggerDigitizing(handle, cfg->tr_digitize ? CAEN_DGTZ_ENABLE : CAEN_DGTZ_DISABLE),
              "SetFastTriggerDigitizing");
    DGTZ_CALL(CAEN_DGTZ_SetFastTriggerMode(handle, cfg->tr_trigger_enabled ? CAEN_DGTZ_TRGMODE_ACQ_ONLY : CAEN_DGTZ_TRGMODE_DISABLED),
              "SetFastTriggerMode");

    DGTZ_CALL(CAEN_DGTZ_SetRecordLength(handle, (uint32_t)cfg->record_length), "SetRecordLength");
    DGTZ_CALL(CAEN_DGTZ_GetRecordLength(handle, &record_length), "GetRecordLength");
    dev->info.record_length = (int32_t)record_length;

    DGTZ_CALL(CAEN_DGTZ_SetPostTriggerSize(handle, (uint32_t)cfg->post_trigger_percent), "SetPostTriggerSize");
    DGTZ_CALL(CAEN_DGTZ_SetIOLevel(handle, CAEN_DGTZ_IOLevel_NIM), "SetIOLevel");
    DGTZ_CALL(CAEN_DGTZ_SetMaxNumEventsBLT(handle, (uint32_t)cfg->max_events_per_transfer), "SetMaxNumEventsBLT");
    DGTZ_CALL(CAEN_DGTZ_SetAcquisitionMode(handle, CAEN_DGTZ_SW_CONTROLLED), "SetAcquisitionMode");
    DGTZ_CALL(CAEN_DGTZ_SetExtTriggerInputMode(handle, CAEN_DGTZ_TRGMODE_DISABLED), "SetExtTriggerInputMode");
    DGTZ_CALL(CAEN_DGTZ_SetGroupEnableMask(handle, dev->group_mask), "SetGroupEnableMask");

    for (g = 0; g < DGTZ_NUM_GROUPS; g++) {
        if (!(dev->group_mask & (1u << g)))
            continue;

        for (j = 0; j < 8; j++) {
            int ch = g * 8 + j;
            /* percentual (-50..+50) -> valor do DAC de 16 bits */
            uint32_t dac = (uint32_t)((cfg->channel_dc_offset_percent[ch] + 50.0f) * 65535.0f / 100.0f);
            DGTZ_CALL(CAEN_DGTZ_SetChannelDCOffset(handle, (uint32_t)ch, dac), "SetChannelDCOffset");
        }

        /* Mesmo comportamento do código original: a polaridade é aplicada por grupo. */
        DGTZ_CALL(CAEN_DGTZ_SetTriggerPolarity(handle, (uint32_t)g,
                      cfg->trigger_falling_edge ? CAEN_DGTZ_TriggerOnFallingEdge : CAEN_DGTZ_TriggerOnRisingEdge),
                  "SetTriggerPolarity");
    }

    DGTZ_CALL(CAEN_DGTZ_SetDRS4SamplingFrequency(handle, (CAEN_DGTZ_DRS4Frequency_t)cfg->sampling_frequency),
              "SetDRS4SamplingFrequency");

    /* O TR0 é compartilhado pelos dois grupos: programa os dois. */
    for (g = 0; g < DGTZ_NUM_GROUPS; g++) {
        DGTZ_CALL(CAEN_DGTZ_SetGroupFastTriggerDCOffset(handle, (uint32_t)g, cfg->tr_dc_offset), "SetGroupFastTriggerDCOffset");
        DGTZ_CALL(CAEN_DGTZ_SetGroupFastTriggerThreshold(handle, (uint32_t)g, cfg->tr_threshold), "SetGroupFastTriggerThreshold");
    }

    return DGTZ_OK;
}

/* Correção automática dos dados do DRS4 (tabelas gravadas na placa). */
DgtzStatus dgtz_enable_corrections(DgtzDevice *dev)
{
    CAEN_DGTZ_DRS4Frequency_t frequency = (CAEN_DGTZ_DRS4Frequency_t)dev->cfg.sampling_frequency;

    DGTZ_CALL(CAEN_DGTZ_LoadDRS4CorrectionData(dev->handle, frequency), "LoadDRS4CorrectionData");
    DGTZ_CALL(CAEN_DGTZ_EnableDRS4Correction(dev->handle), "EnableDRS4Correction");
    return DGTZ_OK;
}
