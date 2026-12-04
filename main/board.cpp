#include "board.h"

#include "core/schedule.h"
#include "driver/ledc.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_check.h"
#include "esp_io_expander_tca9554.h"

namespace board {
namespace {

i2c_master_bus_handle_t bus0, bus1;
i2c_master_dev_handle_t touchDev, rtcDev;
esp_io_expander_handle_t expander;
adc_oneshot_unit_handle_t adc;
adc_cali_handle_t adcCali;

i2c_master_bus_handle_t newBus(i2c_port_num_t port, gpio_num_t sda, gpio_num_t scl) {
  i2c_master_bus_config_t cfg = {};
  cfg.i2c_port = port;
  cfg.sda_io_num = sda;
  cfg.scl_io_num = scl;
  cfg.clk_source = I2C_CLK_SRC_DEFAULT;
  cfg.glitch_ignore_cnt = 7;
  cfg.flags.enable_internal_pullup = true;
  i2c_master_bus_handle_t bus;
  ESP_ERROR_CHECK(i2c_new_master_bus(&cfg, &bus));
  return bus;
}

i2c_master_dev_handle_t newDevice(i2c_master_bus_handle_t bus, uint8_t addr, uint32_t hz) {
  i2c_device_config_t cfg = {};
  cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  cfg.device_address = addr;
  cfg.scl_speed_hz = hz;
  i2c_master_dev_handle_t dev;
  ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &cfg, &dev));
  return dev;
}

int bcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
uint8_t toBcd(int v) { return static_cast<uint8_t>(((v / 10) << 4) | (v % 10)); }

}  // namespace

void init() {
  bus0 = newBus(I2C_NUM_0, I2C_SDA, I2C_SCL);
  bus1 = newBus(I2C_NUM_1, TOUCH_SDA, TOUCH_SCL);
  touchDev = newDevice(bus1, TOUCH_ADDR, 300000);
  rtcDev = newDevice(bus0, RTC_ADDR, 100000);

  ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca9554(bus0, ESP_IO_EXPANDER_I2C_TCA9554_ADDRESS_000, &expander));
  uint32_t outputs = EXIO_BL_EN | EXIO_LCD_RST | EXIO_SYS_EN | EXIO_SPK_EN;
  ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, outputs, IO_EXPANDER_OUTPUT));
  exio(EXIO_SYS_EN, true);  // zadrži napajanje pri delu na bateriji
  exio(EXIO_BL_EN, false);
  exio(EXIO_SPK_EN, false);

  ledc_timer_config_t timer = {};
  timer.speed_mode = LEDC_LOW_SPEED_MODE;
  timer.duty_resolution = LEDC_TIMER_8_BIT;
  timer.timer_num = LEDC_TIMER_3;
  timer.freq_hz = 50000;
  timer.clk_cfg = LEDC_AUTO_CLK;
  ESP_ERROR_CHECK(ledc_timer_config(&timer));
  ledc_channel_config_t ch = {};
  ch.gpio_num = LCD_BACKLIGHT;
  ch.speed_mode = LEDC_LOW_SPEED_MODE;
  ch.channel = LEDC_CHANNEL_1;
  ch.timer_sel = LEDC_TIMER_3;
  ch.duty = 255;  // obrnjena logika: 255 = ugasnjeno
  ESP_ERROR_CHECK(ledc_channel_config(&ch));

  gpio_config_t keys = {};
  keys.pin_bit_mask = (1ULL << KEY_BOOT) | (1ULL << KEY_PWR);
  keys.mode = GPIO_MODE_INPUT;
  keys.pull_up_en = GPIO_PULLUP_ENABLE;
  ESP_ERROR_CHECK(gpio_config(&keys));

  adc_oneshot_unit_init_cfg_t unit = {};
  unit.unit_id = ADC_UNIT_1;
  ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit, &adc));
  adc_oneshot_chan_cfg_t chan = {};
  chan.atten = ADC_ATTEN_DB_12;
  chan.bitwidth = ADC_BITWIDTH_12;
  ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, ADC_CHANNEL_3, &chan));
  adc_cali_curve_fitting_config_t cali = {};
  cali.unit_id = ADC_UNIT_1;
  cali.atten = ADC_ATTEN_DB_12;
  cali.bitwidth = ADC_BITWIDTH_12;
  if (adc_cali_create_scheme_curve_fitting(&cali, &adcCali) != ESP_OK) adcCali = nullptr;
}

i2c_master_bus_handle_t i2cBus() { return bus0; }
i2c_master_dev_handle_t touchDevice() { return touchDev; }

void exio(uint32_t mask, bool level) {
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_io_expander_set_level(expander, mask, level ? 1 : 0));
}

void backlight(int percent) {
  percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
  ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 255 - percent * 255 / 100);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
  exio(EXIO_BL_EN, percent > 0);
}

void speakerEnable(bool on) { exio(EXIO_SPK_EN, on); }

void powerOff() {
  backlight(0);
  exio(EXIO_SYS_EN, false);
}

int batteryPercent() {
  int raw = 0, mv = 0;
  if (adc_oneshot_read(adc, ADC_CHANNEL_3, &raw) != ESP_OK) return -1;
  if (!adcCali || adc_cali_raw_to_voltage(adcCali, raw, &mv) != ESP_OK) mv = raw * 3300 / 4095;
  mv *= 3;  // delilnik na plošči
  if (mv < 2800) return -1;
  int p = (mv - 3300) * 100 / (4150 - 3300);
  return p < 0 ? 0 : p > 100 ? 100 : p;
}

// PCF85063: registri 0x04..0x0A, čas hranimo v UTC
bool rtcRead(time_t& utc) {
  uint8_t reg = 0x04, b[7];
  if (i2c_master_transmit_receive(rtcDev, &reg, 1, b, 7, 100) != ESP_OK) return false;
  if (b[0] & 0x80) return false;  // oscilator se je vmes ustavil
  int sec = bcd(b[0] & 0x7F), min = bcd(b[1] & 0x7F), hour = bcd(b[2] & 0x3F), day = bcd(b[3] & 0x3F),
      mon = bcd(b[5] & 0x1F), year = 2000 + bcd(b[6]);
  if (year < 2025 || mon < 1 || mon > 12 || day < 1 || day > 31 || hour > 23 || min > 59 || sec > 59) return false;
  utc = static_cast<time_t>(core::daysFromCivil(year, mon, day)) * 86400 + hour * 3600 + min * 60 + sec;
  return true;
}

bool rtcWrite(time_t utc) {
  struct tm t;
  gmtime_r(&utc, &t);
  uint8_t b[8] = {0x04,
                  toBcd(t.tm_sec),
                  toBcd(t.tm_min),
                  toBcd(t.tm_hour),
                  toBcd(t.tm_mday),
                  static_cast<uint8_t>(t.tm_wday),
                  toBcd(t.tm_mon + 1),
                  toBcd((t.tm_year + 1900) % 100)};
  return i2c_master_transmit(rtcDev, b, sizeof(b), 100) == ESP_OK;
}

}  // namespace board
