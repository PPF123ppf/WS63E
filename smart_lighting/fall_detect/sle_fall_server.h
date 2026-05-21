/*
 * SLE Fall Detection Server - API
 * Detection end: broadcasts via SLE, sends fall alerts to client
 */
#ifndef SLE_FALL_SERVER_H
#define SLE_FALL_SERVER_H

#include <stdint.h>
#include "errcode.h"

/* Initialize SLE server (enable SLE, register callbacks, add service). Call before WiFi. */
errcode_t sle_fall_server_init(void);

/* Start advertising (call after WiFi/radar init, retry on ERRCODE_SLE_NOT_READY). */
errcode_t sle_fall_server_start_adv(void);

/* Send alert message to connected client. Returns ERRCODE_SUCC on success. */
errcode_t sle_fall_server_send_alert(const char *msg, uint16_t len);

/* Check if a client is currently connected */
uint16_t sle_fall_server_is_connected(void);

#endif
