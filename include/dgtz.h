/*
 * dgtz.h - API pública da biblioteca do digitizer CAEN DT5742 (família x742).
 *
 * Princípios:
 *  - A DLL só adquire dados. Baseline, amplitude, tempo etc. são calculados no C#.
 *  - Sem variáveis globais de estado: tudo fica no handle (DgtzDevice).
 *  - Sem printf: mensagens saem pelo callback de log; o detalhe do último erro
 *    fica em dgtz_last_error().
 *  - Convenção de chamada: cdecl. Plataforma: Windows x64.
 *
 * Fluxo típico:
 *    DgtzConfig cfg;  dgtz_config_default(&cfg);  (ajusta o que precisar)
 *    DgtzDevice* dev; dgtz_open(&cfg, &dev);
 *    DgtzInfo info;   dgtz_get_info(dev, &info);   (mapa de slots, taxa, tamanho)
 *    dgtz_start(dev);
 *    dgtz_read_events(dev, ...);  (quantas vezes quiser)
 *    dgtz_stop(dev);
 *    dgtz_close(dev);
 */
#ifndef DGTZ_H
#define DGTZ_H

#include <stdint.h>

#ifdef DGTZ_BUILD
    #define DGTZ_API __declspec(dllexport)
#else
    #define DGTZ_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define DGTZ_NUM_CHANNELS   16                              /* DT5742: 2 grupos x 8 canais */
#define DGTZ_NUM_GROUPS      2
#define DGTZ_MAX_SLOTS      (DGTZ_NUM_CHANNELS + DGTZ_NUM_GROUPS)  /* canais + um TR por grupo */
#define DGTZ_TR_SLOT_BASE   16   /* slot_id = 16 + g  ->  sinal TR do grupo g */

/* Níveis do callback de log. */
#define DGTZ_LOG_INFO     0
#define DGTZ_LOG_WARNING  1
#define DGTZ_LOG_ERROR    2

/* Estado/erro devolvido pelas funções. 0 = sucesso. */
typedef enum {
    DGTZ_OK = 0,
    DGTZ_ERR_INVALID_ARG,       /* argumento ou configuração inválidos */
    DGTZ_ERR_OPEN,              /* não foi possível abrir a placa */
    DGTZ_ERR_BOARD_INFO,        /* falha ao ler informações da placa */
    DGTZ_ERR_UNSUPPORTED,       /* placa não suportada (só DT5742) */
    DGTZ_ERR_PROGRAM,           /* falha ao programar a placa */
    DGTZ_ERR_MEMORY,            /* falha de alocação */
    DGTZ_ERR_NOT_RUNNING,       /* aquisição não iniciada (chame dgtz_start) */
    DGTZ_ERR_TIMEOUT,           /* nenhum evento chegou dentro do tempo */
    DGTZ_ERR_READOUT,           /* falha na leitura dos dados */
    DGTZ_ERR_EVENT_DECODE,      /* falha ao decodificar um evento */
    DGTZ_ERR_BUFFER_TOO_SMALL,  /* buffer de amostras menor que o necessário */
    DGTZ_ERR_OVERTEMP,          /* sobretemperatura na placa */
    DGTZ_ERR_BOARD_FAILURE      /* falha interna da placa (ex.: PLL sem lock) */
} DgtzStatus;

/* Configuração. Sempre comece por dgtz_config_default(). */
typedef struct {
    int32_t  struct_size;               /* sizeof(DgtzConfig): preenchido por dgtz_config_default */

    /* conexão */
    int32_t  link_type;                 /* 0 = USB, 1 = optical link */
    int32_t  link_num;
    int32_t  conet_node;

    /* aquisição */
    int32_t  record_length;             /* amostras por evento: 1024, 520, 256 ou 136 */
    int32_t  post_trigger_percent;      /* 0..100 (% da janela depois do trigger) */
    int32_t  sampling_frequency;        /* 0 = 5 GS/s, 1 = 2.5 GS/s, 2 = 1 GS/s, 3 = 0.75 GS/s */
    uint32_t channel_mask;              /* bit n = canal n (0..15); os grupos usados são habilitados sozinhos */
    int32_t  max_events_per_transfer;   /* eventos por transferência da placa (1..1023) */

    /* entradas analógicas */
    float    channel_dc_offset_percent[DGTZ_NUM_CHANNELS];   /* -50..+50 % da faixa dinâmica */

    /* trigger rápido TR0 */
    int32_t  tr_trigger_enabled;        /* 1 = TR0 dispara a aquisição */
    int32_t  tr_digitize;               /* 1 = o sinal TR0 também é gravado nos dados */
    int32_t  trigger_falling_edge;      /* 1 = borda de descida, 0 = subida */
    uint32_t tr_threshold;              /* valor bruto do DAC (16 bits) */
    uint32_t tr_dc_offset;              /* valor bruto do DAC (16 bits) */
} DgtzConfig;

/* Informações efetivas (lidas da placa depois de programada). */
typedef struct {
    char     model[32];
    int32_t  num_channels;              /* 16 */
    int32_t  num_bits;                  /* 12 */
    double   sample_rate_hz;            /* conforme sampling_frequency */
    int32_t  record_length;             /* efetivo, lido da placa */
    int32_t  slot_count;                /* waveforms por evento no buffer */
    int32_t  slot_id[DGTZ_MAX_SLOTS];   /* 0..15 = canal; 16 + g = TR do grupo g */
} DgtzInfo;

/* Metadados de cada evento. */
typedef struct {
    uint32_t event_counter;
    uint32_t trigger_time_tag[DGTZ_NUM_GROUPS];   /* por grupo, ticks do relógio da placa */
    uint16_t start_index_cell[DGTZ_NUM_GROUPS];   /* por grupo, célula inicial do DRS4 (diagnóstico) */
} DgtzEventMeta;

typedef struct DgtzDevice DgtzDevice;   /* opaco */

typedef void (*DgtzLogFn)(int level, const char* message, void* user);

/* Preenche a configuração com os valores padrão (preset original do WaveDumpConfig_X742.txt). */
DGTZ_API void        dgtz_config_default(DgtzConfig* cfg);

/* Abre a placa, programa conforme cfg e prepara os buffers. A aquisição ainda não começa. */
DGTZ_API DgtzStatus  dgtz_open(const DgtzConfig* cfg, DgtzDevice** dev);

DGTZ_API DgtzStatus  dgtz_get_info(DgtzDevice* dev, DgtzInfo* info);

DGTZ_API DgtzStatus  dgtz_start(DgtzDevice* dev);
DGTZ_API DgtzStatus  dgtz_stop(DgtzDevice* dev);

/*
 * Lê até max_events eventos.
 *
 * samples: buffer do chamador, layout float [evento][slot][amostra], onde os slots seguem
 *          DgtzInfo.slot_id. Capacidade mínima: max_events * slot_count * record_length.
 * meta:    vetor com max_events posições (pode ser NULL se não precisar).
 * events_read: quantos eventos foram realmente gravados.
 *
 * Espera até juntar max_events ou até timeout_ms. Se estourar o tempo com pelo menos um
 * evento, devolve DGTZ_OK com events_read < max_events; sem nenhum evento, DGTZ_ERR_TIMEOUT.
 * Eventos que a placa entregar além do pedido ficam guardados para a próxima chamada.
 */
DGTZ_API DgtzStatus  dgtz_read_events(DgtzDevice* dev, int32_t max_events, int32_t timeout_ms,
                                      float* samples, int32_t samples_capacity,
                                      DgtzEventMeta* meta, int32_t* events_read);

DGTZ_API void        dgtz_close(DgtzDevice* dev);

DGTZ_API const char* dgtz_status_text(DgtzStatus status);

/* Detalhe da última falha. Com dev == NULL, devolve o detalhe da última falha de dgtz_open. */
DGTZ_API const char* dgtz_last_error(DgtzDevice* dev);

/* Callback global de log (chamado na thread que executa a função). fn == NULL desliga. */
DGTZ_API void        dgtz_set_log_callback(DgtzLogFn fn, void* user);

#ifdef __cplusplus
}
#endif

#endif /* DGTZ_H */
