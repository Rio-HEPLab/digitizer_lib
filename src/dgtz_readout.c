/*
 * dgtz_readout.c - mapa de slots e leitura/decodificação de eventos.
 */
#include <string.h>
#include "dgtz_internal.h"   /* antes de windows.h: os headers da CAEN incluem winsock2.h */
#include <windows.h>

DgtzStatus dgtz_readout_reset(DgtzDevice *dev)
{
    dev->readout_size = 0;
    dev->readout_events = 0;
    dev->next_event = 0;
    return DGTZ_OK;
}

/*
 * Slots: primeiro os canais selecionados (ordem crescente), depois o TR de cada
 * grupo habilitado (se tr_digitize). slot_group/slot_index dizem onde ler no evento.
 */
DgtzStatus dgtz_build_slot_map(DgtzDevice *dev)
{
    int ch, g, count = 0;

    for (ch = 0; ch < DGTZ_NUM_CHANNELS; ch++) {
        if (!((dev->cfg.channel_mask >> ch) & 1u))
            continue;
        dev->info.slot_id[count] = ch;
        dev->slot_group[count] = ch / 8;
        dev->slot_index[count] = ch % 8;
        count++;
    }

    if (dev->cfg.tr_digitize) {
        for (g = 0; g < DGTZ_NUM_GROUPS; g++) {
            if (!(dev->group_mask & (1u << g)))
                continue;
            dev->info.slot_id[count] = DGTZ_TR_SLOT_BASE + g;
            dev->slot_group[count] = g;
            dev->slot_index[count] = DGTZ_TR_INDEX_IN_GROUP;
            count++;
        }
    }

    dev->info.slot_count = count;
    return DGTZ_OK;
}

/* Lê um bloco de eventos da placa para o buffer interno. */
static DgtzStatus fetch_from_board(DgtzDevice *dev)
{
    CAEN_DGTZ_ErrorCode ret;
    uint32_t size = 0;
    uint32_t events = 0;

    dev->readout_size = 0;
    dev->readout_events = 0;
    dev->next_event = 0;

    ret = CAEN_DGTZ_ReadData(dev->handle, CAEN_DGTZ_SLAVE_TERMINATED_READOUT_MBLT, dev->readout_buffer, &size);
    if (ret != CAEN_DGTZ_Success) {
        dgtz_set_error(dev, "ReadData failed (CAEN error code %d).", (int)ret);
        return DGTZ_ERR_READOUT;
    }

    if (size != 0) {
        ret = CAEN_DGTZ_GetNumEvents(dev->handle, dev->readout_buffer, size, &events);
        if (ret != CAEN_DGTZ_Success) {
            dgtz_set_error(dev, "GetNumEvents failed (CAEN error code %d).", (int)ret);
            return DGTZ_ERR_READOUT;
        }
        dev->readout_size = size;
        dev->readout_events = events;
    } else {
        /* Sem dados: aproveita para checar sobretemperatura. */
        uint32_t acq_status = 0;
        if (CAEN_DGTZ_ReadRegister(dev->handle, CAEN_DGTZ_ACQ_STATUS_ADD, &acq_status) == CAEN_DGTZ_Success &&
            (acq_status & (1u << 19))) {
            dgtz_set_error(dev, "Over temperature detected on the board.");
            return DGTZ_ERR_OVERTEMP;
        }
    }
    return DGTZ_OK;
}

/* Decodifica o evento 'index' do buffer interno e copia os slots para 'dest'. */
static DgtzStatus decode_event(DgtzDevice *dev, int32_t index, float *dest, DgtzEventMeta *meta)
{
    CAEN_DGTZ_EventInfo_t event_info;
    CAEN_DGTZ_ErrorCode ret;
    char *event_ptr = NULL;
    int32_t record_length = dev->info.record_length;
    int32_t slot, i, g;

    ret = CAEN_DGTZ_GetEventInfo(dev->handle, dev->readout_buffer, dev->readout_size, index, &event_info, &event_ptr);
    if (ret != CAEN_DGTZ_Success) {
        dgtz_set_error(dev, "GetEventInfo failed (CAEN error code %d).", (int)ret);
        return DGTZ_ERR_EVENT_DECODE;
    }
    ret = CAEN_DGTZ_DecodeEvent(dev->handle, event_ptr, (void **)&dev->event);
    if (ret != CAEN_DGTZ_Success) {
        dgtz_set_error(dev, "DecodeEvent failed (CAEN error code %d).", (int)ret);
        return DGTZ_ERR_EVENT_DECODE;
    }

    for (slot = 0; slot < dev->info.slot_count; slot++) {
        int32_t group = dev->slot_group[slot];
        int32_t channel = dev->slot_index[slot];
        const float *src;
        float *dst = dest + (size_t)slot * (size_t)record_length;

        if (!dev->event->GrPresent[group]) {
            dgtz_set_error(dev, "Group %d is missing in the event.", (int)group);
            return DGTZ_ERR_EVENT_DECODE;
        }
        if ((int32_t)dev->event->DataGroup[group].ChSize[channel] < record_length) {
            dgtz_set_error(dev, "Group %d channel index %d has %u samples, expected %d.",
                           (int)group, (int)channel,
                           (unsigned)dev->event->DataGroup[group].ChSize[channel], (int)record_length);
            return DGTZ_ERR_EVENT_DECODE;
        }

        src = dev->event->DataGroup[group].DataChannel[channel];
        for (i = 0; i < record_length; i++)
            dst[i] = (float)src[i];
    }

    if (meta != NULL) {
        memset(meta, 0, sizeof(*meta));
        meta->event_counter = event_info.EventCounter;
        for (g = 0; g < DGTZ_NUM_GROUPS; g++) {
            if (dev->event->GrPresent[g]) {
                meta->trigger_time_tag[g] = dev->event->DataGroup[g].TriggerTimeTag;
                meta->start_index_cell[g] = (uint16_t)dev->event->DataGroup[g].StartIndexCell;
            }
        }
    }
    return DGTZ_OK;
}

DgtzStatus dgtz_read_events(DgtzDevice *dev, int32_t max_events, int32_t timeout_ms,
                            float *samples, int32_t samples_capacity,
                            DgtzEventMeta *meta, int32_t *events_read)
{
    int32_t count = 0;
    int64_t floats_per_event;
    ULONGLONG start;

    if (events_read != NULL)
        *events_read = 0;
    if (dev == NULL || samples == NULL || events_read == NULL || max_events < 1 || timeout_ms < 0)
        return DGTZ_ERR_INVALID_ARG;
    if (!dev->running) {
        dgtz_set_error(dev, "Acquisition is not running: call dgtz_start first.");
        return DGTZ_ERR_NOT_RUNNING;
    }

    floats_per_event = (int64_t)dev->info.slot_count * dev->info.record_length;
    if ((int64_t)max_events * floats_per_event > (int64_t)samples_capacity) {
        dgtz_set_error(dev, "Sample buffer too small: need %lld floats, got %d.",
                       (long long)((int64_t)max_events * floats_per_event), (int)samples_capacity);
        return DGTZ_ERR_BUFFER_TOO_SMALL;
    }

    start = GetTickCount64();

    while (count < max_events) {
        DgtzStatus status;

        if (dev->next_event >= (int32_t)dev->readout_events) {
            status = fetch_from_board(dev);
            if (status != DGTZ_OK)
                return status;

            if (dev->readout_events == 0) {
                if (GetTickCount64() - start >= (ULONGLONG)timeout_ms)
                    break;
                Sleep(1);
                continue;
            }
        }

        status = decode_event(dev, dev->next_event, samples + (size_t)count * (size_t)floats_per_event,
                              meta != NULL ? &meta[count] : NULL);
        if (status != DGTZ_OK)
            return status;

        dev->next_event++;
        count++;
    }

    *events_read = count;
    return count > 0 ? DGTZ_OK : DGTZ_ERR_TIMEOUT;
}
