/*
 * dgtz_internal.h - definições compartilhadas entre os arquivos da biblioteca.
 * Não faz parte da API pública.
 */
#ifndef DGTZ_INTERNAL_H
#define DGTZ_INTERNAL_H

#include <CAENDigitizer.h>
#include <CAENDigitizerType.h>
#include "dgtz.h"

#define DGTZ_TR_INDEX_IN_GROUP   8      /* o TR é o canal de índice 8 dentro de cada grupo */
#define DGTZ_ERROR_TEXT_SIZE     256

struct DgtzDevice {
    int                    handle;      /* handle da biblioteca CAEN */
    DgtzConfig             cfg;         /* cópia da configuração usada */
    DgtzInfo               info;
    uint32_t               group_mask;  /* grupos habilitados (bit g) */

    /* Onde ler cada slot dentro do evento decodificado: grupo e índice no grupo. */
    int32_t                slot_group[DGTZ_MAX_SLOTS];
    int32_t                slot_index[DGTZ_MAX_SLOTS];

    CAEN_DGTZ_X742_EVENT_t *event;      /* evento decodificado (alocado uma vez) */

    /* Buffer de leitura da placa. Pode conter mais eventos do que o pedido. */
    char                  *readout_buffer;
    uint32_t               readout_size;
    uint32_t               readout_events;
    int32_t                next_event;  /* próximo evento do buffer a ser entregue */

    int                    running;
    char                   last_error[DGTZ_ERROR_TEXT_SIZE];
};

/* dgtz_log.c */
void dgtz_log(DgtzDevice *dev, int level, const char *format, ...);
void dgtz_set_error(DgtzDevice *dev, const char *format, ...);
void dgtz_clear_error(DgtzDevice *dev);
void dgtz_store_open_error(const char *text);

/* dgtz_config.c */
DgtzStatus dgtz_validate_config(const DgtzConfig *cfg, char *error, int error_size);
DgtzStatus dgtz_program_board(DgtzDevice *dev);
DgtzStatus dgtz_check_board_failure(DgtzDevice *dev);
DgtzStatus dgtz_enable_corrections(DgtzDevice *dev);
double     dgtz_sample_rate_hz(int sampling_frequency);

/* dgtz_readout.c */
DgtzStatus dgtz_readout_reset(DgtzDevice *dev);
DgtzStatus dgtz_build_slot_map(DgtzDevice *dev);

#endif /* DGTZ_INTERNAL_H */
