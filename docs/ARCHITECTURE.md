# Biblioteca do digitizer (dgtz) — arquitetura e decisões

Refatoração da antiga `DigitizerLib` (WaveDump adaptado) para uma biblioteca enxuta, só para o **CAEN DT5742** (família x742, 2 grupos × 8 canais + TR0). Branch: `refactor`.

## Objetivos

- Manter as funcionalidades já usadas: scans (amplitude por ponto) e Waveform Plot.
- Permitir ler **vários canais ao mesmo tempo** e **vários eventos por chamada**.
- Remover duplicação (o laço de leitura estava copiado 7 vezes) e o estado global.
- Entregar dados brutos; todo o tratamento (baseline, amplitude, tempo) fica no C#.
- Servir também ao Time Resolution, usando o TR0 digitalizado como referência de tempo.

## Decisões

| Tema | Decisão |
|---|---|
| Placas suportadas | Só x742 desktop (DT5742). Outras famílias e a versão VME (4 grupos) ficam de fora. |
| Escopo da DLL | Só adquire. Nada de baseline/min/max em C. |
| Tipo dos dados | `float` (valor já corrigido pelo DRS4), sem subtrair baseline e sem truncar para inteiro. |
| Configuração | Struct `DgtzConfig` passada pelo C#. Sem parser de `.txt`. Valores padrão em `dgtz_config_default()` (fonte única); "voltar ao default" = chamar essa função. Não há múltiplos presets. |
| Calibração | Nenhuma (nem DC offset, nem threshold relativo). Correção do DRS4 em modo AUTO (tabelas da placa). |
| Trigger | Só TR0 (hardware). Trigger por software fica como melhoria futura. |
| Estado | Handle opaco (`DgtzDevice*`); sem globais (exceto o callback de log). |
| Erros/log | Códigos `DgtzStatus` + `dgtz_last_error()`; mensagens por callback de log. Sem `printf`. Textos em inglês. |
| Metadados por evento | `event_counter`, `trigger_time_tag[g]` e `start_index_cell[g]`. |
| Plataforma | Windows x64, MinGW-w64, cdecl. |

## API (resumo)

Header: `include/dgtz.h`.

```
dgtz_config_default(cfg)                     preenche o preset padrão
dgtz_open(cfg, &dev)                         abre e programa a placa (não inicia a aquisição)
dgtz_get_info(dev, &info)                    taxa, tamanho do evento, mapa de slots
dgtz_start(dev) / dgtz_stop(dev)
dgtz_read_events(dev, max_events, timeout_ms, samples, capacity, meta, &read)
dgtz_close(dev)
dgtz_status_text(st) / dgtz_last_error(dev) / dgtz_set_log_callback(fn, user)
```

### Slots

Um **slot** é uma waveform dentro de um evento. O buffer `samples` tem layout `float [evento][slot][amostra]`.

- Slots = canais selecionados em `channel_mask` (ordem crescente) + o TR de cada grupo habilitado (se `tr_digitize`).
- `DgtzInfo.slot_id[]` diz o que é cada slot: 0..15 = canal; `16 + g` = TR do grupo g.
- Capacidade mínima do buffer: `max_events × slot_count × record_length` floats.

### Por que um TR por grupo

O TR0 é um conector só, mas é dividido entre os dois chips DRS4 do mezanino (dois ADCs e dois buffers de memória). Cada grupo habilitado grava a sua cópia (canal de índice 8 do grupo), com pequenas diferenças entre as duas. Para medir o tempo de um pulso, usar o TR **do mesmo grupo** do canal (canais 0–7 → TR do grupo 0; canais 8–15 → TR do grupo 1). O manual do DT5742 (seção Fast Trigger) indica que a resolução de tempo mais fina é obtida com sinal e TR0 no mesmo grupo.

### Comportamento de `dgtz_read_events`

- Espera até juntar `max_events` ou estourar `timeout_ms`.
- Estouro de tempo com pelo menos 1 evento: `DGTZ_OK` com `events_read < max_events`. Sem nenhum: `DGTZ_ERR_TIMEOUT`.
- Eventos que a placa entregar além do pedido ficam no buffer interno para a próxima chamada. `dgtz_stop`/`dgtz_start` descartam o que sobrou.
- Cancelamento (botão Stop) é feito no C#: chamadas com timeout curto (100–200 ms) em laço, conferindo o `CancellationToken`.
- Uso típico: scan = `start` → `read_events(N)` → `stop` (ou `start` no início do scan); viewer/Time Resolution = `start` uma vez e `read_events` em laço.

## Valores padrão (preset do `WaveDumpConfig_X742.txt`)

| Parâmetro | Valor |
|---|---|
| Conexão | USB, link 0, nó 0 |
| `record_length` | 1024 (opções do x742: 1024, 520, 256, 136) |
| `post_trigger_percent` | 50 |
| `sampling_frequency` | 0 (5 GS/s) |
| `channel_mask` | 0x00FF (grupo 0) |
| `max_events_per_transfer` | 1023 |
| `channel_dc_offset_percent` | ch0 = 3 %, demais 0 % |
| `tr_trigger_enabled` / `tr_digitize` | 1 / 1 |
| `trigger_falling_edge` | 1 (era `PULSE_POLARITY NEGATIVE`) |
| `tr_threshold` / `tr_dc_offset` | 20934 / 32768 (valores brutos do DAC) |

Observações sobre o código original:

- A "polaridade" do arquivo só afetava `SetTriggerPolarity` (borda do trigger); por isso o campo se chama `trigger_falling_edge`.
- O `DC_OFFSET 10` do bloco `[0]` era ignorado, pois `GRP_CH_DC_OFFSET` define os 8 canais.
- O hardware lê o grupo inteiro; `channel_mask` escolhe o que é copiado para o buffer.

## Organização dos arquivos

```
include/dgtz.h            API pública
src/dgtz_internal.h       estruturas internas
src/dgtz_device.c         open / info / start / stop / close
src/dgtz_config.c         preset, validação, programação da placa, correções DRS4
src/dgtz_readout.c        mapa de slots, leitura e decodificação de eventos
src/dgtz_log.c            callback de log, último erro, textos de status
tools/dgtz_smoke.c        teste de fumaça (abre, lê N eventos, imprime resumo)
build.bat                 gera dgtz.dll e dgtz_smoke.exe
docs/                     este documento e o WaveDumpConfig_X742.txt original (referência)
legacy/                   código antigo (DigitizerLib + WaveDump); remover depois da migração do C#
```

## Plano

1. [feito] Especificação da API.
2. [feito] Núcleo em C (device, config, readout, log) + teste de fumaça + build.
3. [feito] Compilado com os headers reais da CAEN e validado na placa com `dgtz_smoke.exe` (10 eventos numa chamada, trigger a ~1 kHz, TR visível, correção DRS4 aplicada).
4. [feito] Wrapper C# (`Core\Caen`: P/Invoke, configurações, dispositivo, buffer de eventos) e fachada compatível `Core\Digitizer.cs` (convenção da DLL antiga: `Configure()` devolve 0 = sucesso, diferente de zero = falha). Validado na placa: abre, plota, timeout sem trigger funciona. Pela fachada: ~70 waveforms/s (limitado pelo viewer e pelo start/stop a cada leitura).
5. [feito, falta validar com pulso real] `CaenDigitizerSource : IBlockSource` (leitura contínua, TR do mesmo grupo) usada pela tela de Time Resolution (opção "Digitizer (CAEN DT5742)"). `WaveformBlock` ganhou modo float.
6. [feito, falta validar com pulso real] Waveform Plot com digitizer: vários canais escolhidos pelo usuário e TR de cada grupo no mesmo gráfico, leitura contínua (inicia uma vez, lê lotes de até 50 eventos, mostra o último).
7. [pendente] Remover `legacy/` e a `DigitizerLib.dll` antiga (depois de validar o scan com a fachada).

## Integração no C# (FAST_Scan, pasta `Core\Caen`)

| Arquivo | Papel |
|---|---|
| `DgtzNative.cs` | P/Invoke da `dgtz.dll` (structs espelham `dgtz.h`) |
| `DigitizerSettings.cs` | configuração; padrão vem da DLL (`ResetToDefault`) |
| `DgtzDevice.cs` | abrir/iniciar/parar/ler eventos; `DigitizerInfo` (mapa de slots), `DigitizerEventBlock`, `DigitizerException`; leitura em fatias de 200 ms para o cancelamento reagir |
| `CaenDigitizerSource.cs` | `IBlockSource` para o Time Resolution (canal medido + TR do mesmo grupo) |
| `Core\Digitizer.cs` | fachada compatível com o `Scan.cs` (cada leitura = start, 1 evento, stop) |

Notas operacionais:

- `dgtz.dll` precisa estar na pasta do executável: `bin\Debug` (configuração AnyCPU) e `bin\x64\Debug`. Falta de DLL aparece como "dgtz.dll (or a CAEN library it depends on) was not found".
- A `CAENDigitizer.dll` (x64) da CAEN precisa ser encontrada pelo Windows (PATH).
- O antivírus já bloqueou o `FAST_Scan.exe` recém-compilado (falso positivo): o executável é gerado em `obj\Debug` e a cópia para `bin\Debug` falha. Solução: restaurar da quarentena e excluir as pastas `bin` e `obj` da varredura.
- Placa aberta por uma tela não pode ser aberta por outra ao mesmo tempo (Waveform Plot, Time Resolution e scan).

## Resolução temporal com o digitizer

Cada bloco traz N eventos (padrão 500) de UM canal medido + o TR do mesmo grupo (canais 0 a 7 usam o TR do grupo 0; 8 a 15, o do grupo 1). Para cada evento:

1. Converte as amostras para mV na escala nominal (12 bits sobre 1 Vpp: 1 código = 0,244 mV, zero no código 2048; não é calibração).
2. Baseline = média na janela configurada (padrão -5 a -1 ns em relação ao trigger nominal).
3. Procura o pulso na janela de busca (padrão 0 a 40 ns); rejeita sem pulso, vários pulsos, já acima do limiar, janelas inválidas e (opcional) saturado (códigos 1 e 4094).
4. Amplitude = média das N amostras em torno do pico; nível de referência = fração constante da amplitude (ou limiar fixo); cruzamento = subida do pulso, com interpolação linear entre amostras.
5. No TR digitalizado, acha o cruzamento do nível do TR (borda de descida, padrão -130 mV nominal) numa janela em torno do trigger nominal.
6. Δt = (cruzamento do pulso - cruzamento do TR) x período de amostragem (0,2 ns a 5 GS/s). Como os dois estão no mesmo evento e no mesmo chip DRS4, o jitter entre o trigger e o relógio de amostragem se cancela.
7. Os Δt alimentam o histograma e as estatísticas (média e desvio) da variante "Digitized trigger channel". As variantes com XZero ficam em branco (o digitizer não tem XZero).

Pontos de atenção:

- `TriggerIndex` do bloco é uma aproximação: (100 - post trigger)% das amostras (512 com 50%). A latência real do trigger pode deslocar o TR dessa posição; se aparecer "trigger not found", aumentar a meia-largura da busca do trigger (padrão 1 ns).
- As janelas de baseline e busca são relativas a esse índice; ajustar ao atraso de cabos do setup.
- Limiar de amplitude (padrão 30 mV) e nível do TR estão na escala nominal; o TR do teste de fumaça ia de cerca de +40 mV (linha de base) a -300 mV.
- Resolução do digitizer a 5 GS/s é 200 ps por amostra; a correção temporal do DRS4 vem da biblioteca da CAEN (modo AUTO).

## Pontos a confirmar no hardware

- Polaridade, baseline e amplitude com pulso real no canal medido.
- Que o TR sempre cai dentro da janela de busca em torno de `TriggerIndex` (e qual meia-largura usar).
- Taxa de eventos na leitura contínua (Waveform Plot e Time Resolution).
- Tempo por ponto de um scan 1D curto (fachada: start, 1 evento, stop).
- Canais do grupo 1 (bits 8 a 15) e dois TR no gráfico.
- `SetTriggerPolarity` aplicado por grupo (como no código original).
