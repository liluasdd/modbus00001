#ifndef APPESP01S_H
#define APPESP01S_H

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "usertype.h"
#include "uart.h"   
#include "usart.h"   

#define ESP_UART            huart2   // 改成你接ESP的串口
#define ESP_RX_BUF_SIZE     512
#define ESP_TX_BUF_SIZE     256
#define ESP_CMD_TIMEOUT_MS  3000
#define ESP_IPD_BUF_SIZE    512

typedef struct {
    uint8_t  buf[ESP_RX_BUF_SIZE];
    volatile uint16_t head;
    volatile uint16_t tail;
} esp_ring_t;

extern esp_ring_t esp_rx_ring;

void esp_at_task(void *argument);
int  esp_tcp_send(uint8_t *data, uint16_t len);

void esp_ring_init(void);
void esp_ring_push_isr(uint8_t ch);
int  esp_ring_pop_line(char *out, int maxlen);
int  esp_recv_ipd(uint8_t *out, int out_max, uint16_t *out_len);
int  at_send_expect(const char *cmd, const char *expect, uint32_t timeout_ms);

#endif
