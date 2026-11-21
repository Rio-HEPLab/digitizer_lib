/*
 * dgtz_device.c - abrir, informar, iniciar/parar e fechar a placa.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dgtz_internal.h"   /* antes de windows.h: os headers da CAEN incluem winsock2.h */
#include <windows.h>

static void release_resources(DgtzDevice *dev)
{
    if (dev->event != NULL)
        CAEN_DGTZ_FreeEvent(dev->handle, (void **)&dev->event);
    if (dev->readout_buffer != NULL)
        CAEN_DGTZ_FreeReadoutBuffer(&dev->readout_buffer);
    if (dev->handle >= 0)
        CAEN_DGTZ_CloseDigitizer(dev->handle);
    dev->event = NULL;
    dev->readout_buffer = NULL;
    dev->handle = -1;
}

DgtzStatus dgtz_open(const DgtzConfig *cfg, DgtzDevice **out)
{
    DgtzDevice *dev = NULL;
    CAEN_DGTZ_BoardInfo_t board;
    CAEN_DGTZ_DRS4Frequency_t frequency;
    CAEN_DGTZ_ErrorCode ret;
    DgtzStatus status;
    char error[DGTZ_ERROR_TEXT_SIZE];
    int link_num;
    int firmware_major = 0;
    uint32_t allocated_size = 0;
    int g;

    if (out == NULL)
        return DGTZ_ERR_INVALID_ARG;
    *out = NULL;
    dgtz_clear_error(NULL);

    status = dgtz_validate_config(cfg, error, (int)sizeof(error));
    if (status != DGTZ_OK) {
        dgtz_set_error(NULL, "%s", error);
        return status;
    }

    dev = (DgtzDevice *)calloc(1, sizeof(DgtzDevice));
    if (dev == NULL) {
        dgtz_set_error(NULL, "Cannot allocate the device structure.");
        return DGTZ_ERR_MEMORY;
    }
    dev->handle = -1;
    dev->cfg = *cfg;

    /* Grupos usados = grupos que têm algum canal selecionado. */
    for (g = 0; g < DGTZ_NUM_GROUPS; g++) {
        if ((cfg->channel_mask >> (g * 8)) & 0xFFu)
            dev->group_mask |= (1u << g);
    }

    link_num = cfg->link_num;
    ret = CAEN_DGTZ_OpenDigitizer2((CAEN_DGTZ_ConnectionType)cfg->link_type, (void *)&link_num,
                                   cfg->conet_node, 0, &dev->handle);
    if (ret != CAEN_DGTZ_Success) {
        dev->handle = -1;
        dgtz_set_error(dev, "Cannot open the digitizer (CAEN error code %d).", (int)ret);
        status = DGTZ_ERR_OPEN;
        goto fail;
    }

    ret = CAEN_DGTZ_GetInfo(dev->handle, &board);
    if (ret != CAEN_DGTZ_Success) {
        dgtz_set_error(dev, "Cannot read the board information (CAEN error code %d).", (int)ret);
        status = DGTZ_ERR_BOARD_INFO;
        goto fail;
    }
    dgtz_log(dev, DGTZ_LOG_INFO, "Connected to CAEN digitizer %s (ROC FPGA %s, AMC FPGA %s).",
             board.ModelName, board.ROC_FirmwareRel, board.AMC_FirmwareRel);

    /* Só a família x742 em formato desktop/NIM (2 grupos). */
    if (board.FamilyCode != CAEN_DGTZ_XX742_FAMILY_CODE ||
        board.FormFactor == CAEN_DGTZ_VME64_FORM_FACTOR ||
        board.FormFactor == CAEN_DGTZ_VME64X_FORM_FACTOR) {
        dgtz_set_error(dev, "Unsupported board %s: only the desktop DT5742 is supported.", board.ModelName);
        status = DGTZ_ERR_UNSUPPORTED;
        goto fail;
    }
    sscanf(board.AMC_FirmwareRel, "%d", &firmware_major);
    if (firmware_major >= 128) {
        dgtz_set_error(dev, "The board has a DPP firmware, which is not supported.");
        status = DGTZ_ERR_UNSUPPORTED;
        goto fail;
    }

    strncpy(dev->info.model, board.ModelName, sizeof(dev->info.model) - 1);
    dev->info.num_channels = DGTZ_NUM_CHANNELS;
    dev->info.num_bits = 12;

    status = dgtz_check_board_failure(dev);
    if (status != DGTZ_OK)
        goto fail;

    status = dgtz_program_board(dev);
    if (status != DGTZ_OK)
        goto fail;

    Sleep(300);

    status = dgtz_check_board_failure(dev);
    if (status != DGTZ_OK)
        goto fail;

    status = dgtz_enable_corrections(dev);
    if (status != DGTZ_OK)
        goto fail;

    /* Taxa efetiva lida da placa. */
    ret = CAEN_DGTZ_GetDRS4SamplingFrequency(dev->handle, &frequency);
    if (ret != CAEN_DGTZ_Success) {
        dgtz_set_error(dev, "GetDRS4SamplingFrequency failed (CAEN error code %d).", (int)ret);
        status = DGTZ_ERR_BOARD_INFO;
        goto fail;
    }
    dev->info.sample_rate_hz = dgtz_sample_rate_hz((int)frequency);

    /* Os buffers só podem ser alocados depois de programar a placa. */
    ret = CAEN_DGTZ_AllocateEvent(dev->handle, (void **)&dev->event);
    if (ret != CAEN_DGTZ_Success) {
        dgtz_set_error(dev, "Cannot allocate the event structure (CAEN error code %d).", (int)ret);
        status = DGTZ_ERR_MEMORY;
        goto fail;
    }
    ret = CAEN_DGTZ_MallocReadoutBuffer(dev->handle, &dev->readout_buffer, &allocated_size);
    if (ret != CAEN_DGTZ_Success) {
        dgtz_set_error(dev, "Cannot allocate the readout buffer (CAEN error code %d).", (int)ret);
        status = DGTZ_ERR_MEMORY;
        goto fail;
    }

    status = dgtz_build_slot_map(dev);
    if (status != DGTZ_OK)
        goto fail;
    dgtz_readout_reset(dev);

    dgtz_log(dev, DGTZ_LOG_INFO, "Digitizer configured: %d samples per event at %.3f GS/s, %d slots per event.",
             dev->info.record_length, dev->info.sample_rate_hz / 1e9, dev->info.slot_count);

    *out = dev;
    return DGTZ_OK;

fail:
    /* O detalhe do erro precisa sobreviver ao fim do handle. */
    dgtz_store_open_error(dev->last_error);
    release_resources(dev);
    free(dev);
    return status;
}

DgtzStatus dgtz_get_info(DgtzDevice *dev, DgtzInfo *info)
{
    if (dev == NULL || info == NULL)
        return DGTZ_ERR_INVALID_ARG;
    *info = dev->info;
    return DGTZ_OK;
}

DgtzStatus dgtz_start(DgtzDevice *dev)
{
    CAEN_DGTZ_ErrorCode ret;

    if (dev == NULL)
        return DGTZ_ERR_INVALID_ARG;
    if (dev->running)
        return DGTZ_OK;

    dgtz_clear_error(dev);
    dgtz_readout_reset(dev);

    ret = CAEN_DGTZ_SWStartAcquisition(dev->handle);
    if (ret != CAEN_DGTZ_Success) {
        dgtz_set_error(dev, "SWStartAcquisition failed (CAEN error code %d).", (int)ret);
        return DGTZ_ERR_PROGRAM;
    }
    dev->running = 1;
    return DGTZ_OK;
}

DgtzStatus dgtz_stop(DgtzDevice *dev)
{
    CAEN_DGTZ_ErrorCode ret;

    if (dev == NULL)
        return DGTZ_ERR_INVALID_ARG;
    if (!dev->running)
        return DGTZ_OK;

    ret = CAEN_DGTZ_SWStopAcquisition(dev->handle);
    dev->running = 0;
    dgtz_readout_reset(dev);     /* descarta eventos que sobraram no buffer */
    if (ret != CAEN_DGTZ_Success) {
        dgtz_set_error(dev, "SWStopAcquisition failed (CAEN error code %d).", (int)ret);
        return DGTZ_ERR_PROGRAM;
    }
    return DGTZ_OK;
}

void dgtz_close(DgtzDevice *dev)
{
    if (dev == NULL)
        return;
    if (dev->running)
        dgtz_stop(dev);
    release_resources(dev);
    free(dev);
}
