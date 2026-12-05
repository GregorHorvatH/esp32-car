#include "servo_ctl.h"
#include "driver/mcpwm_prelude.h"

static constexpr uint32_t TICK_HZ      = 1000000;   // 1 тік = 1 мкс
static constexpr uint32_t PERIOD_US    = 20000;     // 50 Гц
static constexpr int      PULSE_MIN_US = 544;       // як у бібліотеці ESP32Servo
static constexpr int      PULSE_MAX_US = 2400;

static mcpwm_cmpr_handle_t s_cmp = nullptr;

bool servoBegin(uint8_t pin) {
  mcpwm_timer_handle_t timer = nullptr;
  mcpwm_timer_config_t tc = {};
  tc.group_id = 0;
  tc.clk_src = MCPWM_TIMER_CLK_SRC_DEFAULT;
  tc.resolution_hz = TICK_HZ;
  tc.period_ticks = PERIOD_US;
  tc.count_mode = MCPWM_TIMER_COUNT_MODE_UP;
  if (mcpwm_new_timer(&tc, &timer) != ESP_OK) return false;

  mcpwm_oper_handle_t oper = nullptr;
  mcpwm_operator_config_t oc = {};
  oc.group_id = 0;
  if (mcpwm_new_operator(&oc, &oper) != ESP_OK) return false;
  mcpwm_operator_connect_timer(oper, timer);

  mcpwm_comparator_config_t cc = {};
  cc.flags.update_cmp_on_tez = true;               // нове значення — з початку наступного періоду
  if (mcpwm_new_comparator(oper, &cc, &s_cmp) != ESP_OK) return false;

  mcpwm_gen_handle_t gen = nullptr;
  mcpwm_generator_config_t gc = {};
  gc.gen_gpio_num = pin;
  if (mcpwm_new_generator(oper, &gc, &gen) != ESP_OK) return false;

  // HIGH на початку періоду, LOW коли лічильник дійшов до ширини імпульсу
  mcpwm_generator_set_action_on_timer_event(gen,
      MCPWM_GEN_TIMER_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, MCPWM_TIMER_EVENT_EMPTY, MCPWM_GEN_ACTION_HIGH));
  mcpwm_generator_set_action_on_compare_event(gen,
      MCPWM_GEN_COMPARE_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, s_cmp, MCPWM_GEN_ACTION_LOW));

  mcpwm_comparator_set_compare_value(s_cmp, (PULSE_MIN_US + PULSE_MAX_US) / 2);
  mcpwm_timer_enable(timer);
  mcpwm_timer_start_stop(timer, MCPWM_TIMER_START_NO_STOP);
  return true;
}

void servoWrite(int angle) {
  if (!s_cmp) return;
  angle = constrain(angle, 0, 180);
  uint32_t us = map(angle, 0, 180, PULSE_MIN_US, PULSE_MAX_US);
  mcpwm_comparator_set_compare_value(s_cmp, us);
}
