#include "dmx_out.h"
#include "config.h"
#include <Arduino.h>
#include <string.h>
#include "driver/uart.h"

namespace {
  uint8_t shared[DMX_SLOTS + 1];   // [0] = start code (always 0)
  uint8_t frame[DMX_SLOTS + 1];    // private copy the task transmits
  portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
  volatile uint32_t frames = 0;

  void dmxTask(void*) {
    const uint8_t zero = 0;
    for (;;) {
      portENTER_CRITICAL(&mux);
      memcpy(frame, shared, sizeof(frame));
      portEXIT_CRITICAL(&mux);

      // BREAK + MAB
      uart_set_baudrate(DMX_UART, 83333);
      uart_write_bytes(DMX_UART, &zero, 1);
      uart_wait_tx_done(DMX_UART, portMAX_DELAY);

      // Start code + slots
      uart_set_baudrate(DMX_UART, 250000);
      uart_write_bytes(DMX_UART, frame, sizeof(frame));
      uart_wait_tx_done(DMX_UART, portMAX_DELAY);

      frames = frames + 1;
      vTaskDelay(1);  // ~40 fps with a full universe
    }
  }
}

namespace DmxOut {

void begin() {
  memset(shared, 0, sizeof(shared));

  uart_config_t cfg = {};
  cfg.baud_rate = 250000;
  cfg.data_bits = UART_DATA_8_BITS;
  cfg.parity = UART_PARITY_DISABLE;
  cfg.stop_bits = UART_STOP_BITS_2;
  cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  cfg.source_clk = UART_SCLK_DEFAULT;

  // RX buffer must exceed the HW FIFO; TX buffer 0 = write blocks until in FIFO.
  uart_driver_install(DMX_UART, 256, 0, 0, nullptr, 0);
  uart_param_config(DMX_UART, &cfg);
  uart_set_pin(DMX_UART, PIN_DMX_TX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);

  // Moderate priority: timing is done by the UART hardware; a late refill only
  // stretches the gap between slots, which DMX allows.
  xTaskCreate(dmxTask, "dmx", 3072, nullptr, 5, nullptr);
}

void set(uint16_t slot, uint8_t value) {
  if (slot < 1 || slot > DMX_SLOTS) return;
  portENTER_CRITICAL(&mux);
  shared[slot] = value;
  portEXIT_CRITICAL(&mux);
}

void setRange(uint16_t firstSlot, const uint8_t* values, uint16_t count) {
  if (firstSlot < 1 || firstSlot > DMX_SLOTS) return;
  if (firstSlot + count - 1 > DMX_SLOTS) count = DMX_SLOTS - firstSlot + 1;
  portENTER_CRITICAL(&mux);
  memcpy(&shared[firstSlot], values, count);
  portEXIT_CRITICAL(&mux);
}

uint32_t framesSent() { return frames; }

}
