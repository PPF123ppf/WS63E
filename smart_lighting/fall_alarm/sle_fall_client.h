/*
 * SLE Fall Detection Client - API
 * Alarm end: scans for server, connects, receives fall alerts
 */
#ifndef SLE_FALL_CLIENT_H
#define SLE_FALL_CLIENT_H

#include <stdint.h>
#include "errcode.h"

/* Callback type: called when an alert message is received from server */
typedef void (*sle_fall_alert_cb_t)(const uint8_t *data, uint16_t len);

/* Initialize SLE client. cb is called when server sends alert. */
errcode_t sle_fall_client_init(sle_fall_alert_cb_t alert_cb);

/* Check if connected to server */
uint16_t sle_fall_client_is_connected(void);

#endif
