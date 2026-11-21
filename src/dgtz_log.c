/*
 * dgtz_log.c - log por callback, texto do último erro e textos de status.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "dgtz_internal.h"

static DgtzLogFn g_log_fn = NULL;
static void     *g_log_user = NULL;

/* Detalhe do último erro de dgtz_open (quando ainda não existe um DgtzDevice). */
static char g_open_error[DGTZ_ERROR_TEXT_SIZE] = "";

void dgtz_set_log_callback(DgtzLogFn fn, void *user)
{
    g_log_fn = fn;
    g_log_user = user;
}

void dgtz_log(DgtzDevice *dev, int level, const char *format, ...)
{
    char text[512];
    va_list args;
    (void)dev;

    if (g_log_fn == NULL)
        return;

    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    text[sizeof(text) - 1] = '\0';

    g_log_fn(level, text, g_log_user);
}

void dgtz_set_error(DgtzDevice *dev, const char *format, ...)
{
    char text[DGTZ_ERROR_TEXT_SIZE];
    va_list args;

    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    text[sizeof(text) - 1] = '\0';

    if (dev != NULL) {
        memcpy(dev->last_error, text, sizeof(text));
    } else {
        memcpy(g_open_error, text, sizeof(text));
    }
    dgtz_log(dev, DGTZ_LOG_ERROR, "%s", text);
}

void dgtz_store_open_error(const char *text)
{
    /* Copia o detalhe para o erro global do dgtz_open sem registrar de novo no log. */
    snprintf(g_open_error, sizeof(g_open_error), "%s", text);
}

void dgtz_clear_error(DgtzDevice *dev)
{
    if (dev != NULL)
        dev->last_error[0] = '\0';
    else
        g_open_error[0] = '\0';
}

const char *dgtz_last_error(DgtzDevice *dev)
{
    return dev != NULL ? dev->last_error : g_open_error;
}

const char *dgtz_status_text(DgtzStatus status)
{
    switch (status) {
    case DGTZ_OK:                  return "OK";
    case DGTZ_ERR_INVALID_ARG:     return "Invalid argument or configuration";
    case DGTZ_ERR_OPEN:            return "Cannot open the digitizer";
    case DGTZ_ERR_BOARD_INFO:      return "Cannot read the board information";
    case DGTZ_ERR_UNSUPPORTED:     return "Unsupported board (only the DT5742 is supported)";
    case DGTZ_ERR_PROGRAM:         return "Cannot program the digitizer";
    case DGTZ_ERR_MEMORY:          return "Memory allocation failed";
    case DGTZ_ERR_NOT_RUNNING:     return "Acquisition is not running";
    case DGTZ_ERR_TIMEOUT:         return "Timeout waiting for events";
    case DGTZ_ERR_READOUT:         return "Readout error";
    case DGTZ_ERR_EVENT_DECODE:    return "Event decoding error";
    case DGTZ_ERR_BUFFER_TOO_SMALL: return "Sample buffer is too small";
    case DGTZ_ERR_OVERTEMP:        return "Over temperature";
    case DGTZ_ERR_BOARD_FAILURE:   return "Board failure";
    default:                       return "Unknown status";
    }
}
