// AXS15231B po QSPI + LVGL 9. Zaslon je fizično 172x640; LVGL riše ležeče 640x172,
// pred pošiljanjem sliko programsko zavrtimo. Krmilnik v načinu QSPI zahteva celotne okvirje.
#include "display.h"

#include <atomic>
#include <cstring>

#include "board.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_axs15231b.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "sdkconfig.h"
#include "ui/ui.h"

namespace display {
namespace {

constexpr int NATIVE_W = 172, NATIVE_H = 640;
constexpr int CHUNK_LINES = 64;
constexpr size_t FRAME_BYTES = NATIVE_W * NATIVE_H * 2;
constexpr size_t CHUNK_BYTES = NATIVE_W * CHUNK_LINES * 2;

esp_lcd_panel_handle_t panel;
SemaphoreHandle_t transferDone;
uint8_t* rotated;
uint8_t* dmaBuffer;
std::atomic<int64_t> lastTouchUs{-60000000};

bool onTransferDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void*) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(transferDone, &woken);
  return woken == pdTRUE;
}

void flush(lv_display_t* disp, const lv_area_t* area, uint8_t* pixels) {
  const int w = lv_area_get_width(area), h = lv_area_get_height(area);  // 640 x 172
  lv_draw_sw_rgb565_swap(pixels, w * h);
#if CONFIG_URA_DISPLAY_FLIP
  const lv_display_rotation_t rot = LV_DISPLAY_ROTATION_270;
#else
  const lv_display_rotation_t rot = LV_DISPLAY_ROTATION_90;
#endif
  lv_draw_sw_rotate(pixels, rotated, w, h, w * 2, NATIVE_W * 2, rot, LV_COLOR_FORMAT_RGB565);
  for (int y = 0; y < NATIVE_H; y += CHUNK_LINES) {
    memcpy(dmaBuffer, rotated + static_cast<size_t>(y) * NATIVE_W * 2, CHUNK_BYTES);
    esp_lcd_panel_draw_bitmap(panel, 0, y, NATIVE_W, y + CHUNK_LINES, dmaBuffer);
    if (xSemaphoreTake(transferDone, pdMS_TO_TICKS(500)) != pdTRUE) break;
  }
  lv_display_flush_ready(disp);
}

void readTouch(lv_indev_t*, lv_indev_data_t* data) {
  static const uint8_t cmd[11] = {0xb5, 0xab, 0xa5, 0x5a, 0x00, 0x00, 0x00, 0x0e, 0x00, 0x00, 0x00};
  uint8_t b[32] = {};
  data->state = LV_INDEV_STATE_RELEASED;
  if (i2c_master_transmit_receive(board::touchDevice(), cmd, sizeof(cmd), b, sizeof(b), 20) != ESP_OK) return;
  if (b[1] == 0 || b[1] >= 5) return;
  int rawLong = ((b[2] & 0x0F) << 8) | b[3];   // vzdolž daljše stranice (0..640)
  int rawShort = ((b[4] & 0x0F) << 8) | b[5];  // vzdolž krajše stranice (0..172)
  if (rawLong > NATIVE_H) rawLong = NATIVE_H;
  if (rawShort > NATIVE_W) rawShort = NATIVE_W;
  int x = rawLong, y = rawShort;  // ležeče koordinate (ustreza vrtenju za 90 stopinj)
#if CONFIG_URA_TOUCH_MIRROR_X
  x = NATIVE_H - x;
#endif
#if CONFIG_URA_TOUCH_MIRROR_Y
  y = NATIVE_W - 1 - y;
#endif
#if CONFIG_URA_DISPLAY_FLIP
  x = NATIVE_H - x;
  y = NATIVE_W - 1 - y;
#endif
  data->point.x = x < 0 ? 0 : x > NATIVE_H - 1 ? NATIVE_H - 1 : x;
  data->point.y = y < 0 ? 0 : y > NATIVE_W - 1 ? NATIVE_W - 1 : y;
  data->state = LV_INDEV_STATE_PRESSED;
  lastTouchUs = esp_timer_get_time();
}

void lvglTask(void*) {
  ui::create();
  bool lit = false;
  for (;;) {
    uint32_t wait = lv_timer_handler();
    if (!lit) {
      board::exio(board::EXIO_BL_EN, true);
      lit = true;
      wake();
    }
    if (wait > 100) wait = 100;
    if (wait < 5) wait = 5;
    vTaskDelay(pdMS_TO_TICKS(wait));
  }
}

}  // namespace

void wake() { lastTouchUs = esp_timer_get_time(); }
bool recentlyTouched() { return esp_timer_get_time() - lastTouchUs < 20 * 1000000LL; }

void init() {
  transferDone = xSemaphoreCreateBinary();

  spi_bus_config_t bus = {};
  bus.sclk_io_num = board::LCD_CLK;
  bus.data0_io_num = board::LCD_D0;
  bus.data1_io_num = board::LCD_D1;
  bus.data2_io_num = board::LCD_D2;
  bus.data3_io_num = board::LCD_D3;
  bus.max_transfer_sz = CHUNK_BYTES;
  ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO));

  esp_lcd_panel_io_spi_config_t io = {};
  io.cs_gpio_num = board::LCD_CS;
  io.dc_gpio_num = GPIO_NUM_NC;
  io.spi_mode = 3;
  io.pclk_hz = 40 * 1000 * 1000;
  io.trans_queue_depth = 10;
  io.on_color_trans_done = onTransferDone;
  io.lcd_cmd_bits = 32;
  io.lcd_param_bits = 8;
  io.flags.quad_mode = true;
  esp_lcd_panel_io_handle_t panelIo;
  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI3_HOST, &io, &panelIo));

  static const uint8_t zero[] = {0x00};
  static const axs15231b_lcd_init_cmd_t initCmds[] = {
      {0x11, zero, 0, 100},
      {0x29, zero, 0, 100},
  };
  axs15231b_vendor_config_t vendor = {};
  vendor.init_cmds = initCmds;
  vendor.init_cmds_size = sizeof(initCmds) / sizeof(initCmds[0]);
  vendor.flags.use_qspi_interface = 1;
  esp_lcd_panel_dev_config_t dev = {};
  dev.reset_gpio_num = GPIO_NUM_NC;
  dev.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
  dev.bits_per_pixel = 16;
  dev.vendor_config = &vendor;
  ESP_ERROR_CHECK(esp_lcd_new_panel_axs15231b(panelIo, &dev, &panel));

  board::exio(board::EXIO_LCD_RST, true);
  vTaskDelay(pdMS_TO_TICKS(30));
  board::exio(board::EXIO_LCD_RST, false);
  vTaskDelay(pdMS_TO_TICKS(250));
  board::exio(board::EXIO_LCD_RST, true);
  vTaskDelay(pdMS_TO_TICKS(30));
  ESP_ERROR_CHECK(esp_lcd_panel_init(panel));

  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return static_cast<uint32_t>(esp_timer_get_time() / 1000); });
  uint8_t* draw = static_cast<uint8_t*>(heap_caps_aligned_alloc(64, FRAME_BYTES, MALLOC_CAP_SPIRAM));
  rotated = static_cast<uint8_t*>(heap_caps_aligned_alloc(64, FRAME_BYTES, MALLOC_CAP_SPIRAM));
  dmaBuffer = static_cast<uint8_t*>(heap_caps_malloc(CHUNK_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  ESP_ERROR_CHECK(draw && rotated && dmaBuffer ? ESP_OK : ESP_ERR_NO_MEM);

  lv_display_t* disp = lv_display_create(NATIVE_H, NATIVE_W);  // logično ležeče 640 x 172
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(disp, draw, nullptr, FRAME_BYTES, LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(disp, flush);

  lv_indev_t* touch = lv_indev_create();
  lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(touch, readTouch);

  // Vse klice LVGL izvaja samo to opravilo, zato ključavnica ni potrebna.
  xTaskCreatePinnedToCore(lvglTask, "lvgl", 12 * 1024, nullptr, 4, nullptr, 0);
}

}  // namespace display
