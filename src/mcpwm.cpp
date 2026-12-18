
// Dukungan untuk MCPWM, mis untuk H-bridge kontroler motor
//
// s60sc 2024
//

/*
Periferal MCPWM memiliki 2 unit, setiap unit dapat mendukung:
- 3 pasang keluaran PWM (6 pin)
- 3 kesalahan pin masukan untuk mendeteksi kesalahan seperti overcurrent, overvoltage, dll.
- 3 sinkronkan pin masukan ke sinklonkan sinyal keluaran
- 3 pin masukan untuk mengumpulkan umpan balik dari motor yang dikendalikan, menggunakan sensor ruang mis.

MX1508 DC Motor Driver dengan PWM Control
- 4 Input PWM gpio, 2 per motor (forward & reverse)
- Dua sirkuit drive H-channel untuk 2 DC motor 
- 1,5A (Peak 2A)
- 2-10V DC masukan, 1.8-7V Dc output
- Keluaran output out1 - OUT4 yang mengacu ke IN1 ke IN4
- IN1 / OUT1 A1
- IN2 / OUT2 B1
- IN3 / OUT3 A2
- IN4 / OUT4 B2
*/

#include "appGlobals.h"

#if INCLUDE_MCPWM
#if !INCLUDE_PERIPH
#error "Need INCLUDE_PERIPH true"
#endif

// Memuat kode dari github.com/espressif/idf-extra-components/blob/master/bdc_motor yang disesuaikan untuk C++
// - github.com/espressif/idf-extra-components/blob/master/bdc_motor/include/bdc_motor.h
// - github.com/espressif/idf-extra-components/blob/master/bdc_motor/interface/bdc_motor_interface.h
// - github.com/espressif/idf-extra-components/blob/master/bdc_motor/src/bdc_motor.c
// - github.com/espressif/idf-extra-components/tree/master/bdc_motor/src/bdc_motor_mcpwm_impl.c

/*
 * SPDX-FileCopyrightText: 2022 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <string.h>
#include <sys/cdefs.h>
#include "esp_log.h"
#include "esp_check.h"
#include "driver/mcpwm_prelude.h"

// github.com/espressif/idf-extra-components/blob/master/bdc_motor/include/bdc_motor.h (partial)

 /**
 * @brief BDC Motor Configuration
 */
typedef struct {
    uint32_t pwma_gpio_num; /*!< BDC Motor PWM A gpio number */
    uint32_t pwmb_gpio_num; /*!< BDC Motor PWM B nomor gpio */
    uint32_t pwm_freq_hz;   /*!< Frekuensi PWM, di Hz */
} bdc_motor_config_t;

/**
 * @brief BDC Motor MCPWM specific configuration
 */
typedef struct {
    int group_id;           /*!< Nomor grup MCPWM */
    uint32_t resolution_hz; /*!< Resolusi timer MCPWM */
} bdc_motor_mcpwm_config_t;

/**
 * @brief Brushed DC Motor handle
 */
struct bdc_motor_t {
    esp_err_t (*enable)(bdc_motor_t *motor);
    esp_err_t (*disable)(bdc_motor_t *motor);
    esp_err_t (*set_speed)(bdc_motor_t *motor, uint32_t speed);
    esp_err_t (*forward)(bdc_motor_t *motor);
    esp_err_t (*reverse)(bdc_motor_t *motor);
    esp_err_t (*coast)(bdc_motor_t *motor);
    esp_err_t (*brake)(bdc_motor_t *motor);
    esp_err_t (*del)(bdc_motor_t *motor);
};

// github.com/espressif/idf-extra-components/tree/master/bdc_motor/src/bdc_motor_mcpwm_impl.c

typedef struct {
    bdc_motor_t base;
    mcpwm_timer_handle_t timer;
    mcpwm_oper_handle_t oper;
    mcpwm_cmpr_handle_t cmpa;
    mcpwm_cmpr_handle_t cmpb;
    mcpwm_gen_handle_t gena;
    mcpwm_gen_handle_t genb;
} bdc_motor_mcpwm_obj;

typedef struct bdc_motor_t *bdc_motor_handle_t;

static const char *TAG = "bdc_motor";

static esp_err_t bdc_motor_mcpwm_set_speed(bdc_motor_t *motor, uint32_t speed)
{
    bdc_motor_mcpwm_obj *mcpwm_motor = __containerof(motor, bdc_motor_mcpwm_obj, base);
    ESP_RETURN_ON_ERROR(mcpwm_comparator_set_compare_value(mcpwm_motor->cmpa, speed), TAG, "set compare value failed");
    ESP_RETURN_ON_ERROR(mcpwm_comparator_set_compare_value(mcpwm_motor->cmpb, speed), TAG, "set compare value failed");
    return ESP_OK;
}

static esp_err_t bdc_motor_mcpwm_enable(bdc_motor_t *motor)
{
    bdc_motor_mcpwm_obj *mcpwm_motor = __containerof(motor, bdc_motor_mcpwm_obj, base);
    ESP_RETURN_ON_ERROR(mcpwm_timer_enable(mcpwm_motor->timer), TAG, "enable timer failed");
    ESP_RETURN_ON_ERROR(mcpwm_timer_start_stop(mcpwm_motor->timer, MCPWM_TIMER_START_NO_STOP), TAG, "start timer failed");
    return ESP_OK;
}

static esp_err_t bdc_motor_mcpwm_disable(bdc_motor_t *motor)
{
    bdc_motor_mcpwm_obj *mcpwm_motor = __containerof(motor, bdc_motor_mcpwm_obj, base);
    ESP_RETURN_ON_ERROR(mcpwm_timer_start_stop(mcpwm_motor->timer, MCPWM_TIMER_STOP_EMPTY), TAG, "stop timer failed");
    ESP_RETURN_ON_ERROR(mcpwm_timer_disable(mcpwm_motor->timer), TAG, "disable timer failed");
    return ESP_OK;
}

static esp_err_t bdc_motor_mcpwm_forward(bdc_motor_t *motor)
{
    bdc_motor_mcpwm_obj *mcpwm_motor = __containerof(motor, bdc_motor_mcpwm_obj, base);
    ESP_RETURN_ON_ERROR(mcpwm_generator_set_force_level(mcpwm_motor->gena, -1, true), TAG, "disable force level for gena failed");
    ESP_RETURN_ON_ERROR(mcpwm_generator_set_force_level(mcpwm_motor->genb, 0, true), TAG, "set force level for genb failed");
    return ESP_OK;
}

static esp_err_t bdc_motor_mcpwm_reverse(bdc_motor_t *motor)
{
    bdc_motor_mcpwm_obj *mcpwm_motor = __containerof(motor, bdc_motor_mcpwm_obj, base);
    ESP_RETURN_ON_ERROR(mcpwm_generator_set_force_level(mcpwm_motor->genb, -1, true), TAG, "disable force level for genb failed");
    ESP_RETURN_ON_ERROR(mcpwm_generator_set_force_level(mcpwm_motor->gena, 0, true), TAG, "set force level for gena failed");
    return ESP_OK;
}

static esp_err_t bdc_motor_mcpwm_coast(bdc_motor_t *motor)
{
    bdc_motor_mcpwm_obj *mcpwm_motor = __containerof(motor, bdc_motor_mcpwm_obj, base);
    ESP_RETURN_ON_ERROR(mcpwm_generator_set_force_level(mcpwm_motor->gena, 0, true), TAG, "set force level for gena failed");
    ESP_RETURN_ON_ERROR(mcpwm_generator_set_force_level(mcpwm_motor->genb, 0, true), TAG, "set force level for genb failed");
    return ESP_OK;
}

static esp_err_t bdc_motor_mcpwm_brake(bdc_motor_t *motor)
{
    bdc_motor_mcpwm_obj *mcpwm_motor = __containerof(motor, bdc_motor_mcpwm_obj, base);
    ESP_RETURN_ON_ERROR(mcpwm_generator_set_force_level(mcpwm_motor->gena, 1, true), TAG, "set force level for gena failed");
    ESP_RETURN_ON_ERROR(mcpwm_generator_set_force_level(mcpwm_motor->genb, 1, true), TAG, "set force level for genb failed");
    return ESP_OK;
}

static esp_err_t bdc_motor_mcpwm_del(bdc_motor_t *motor)
{
    bdc_motor_mcpwm_obj *mcpwm_motor = __containerof(motor, bdc_motor_mcpwm_obj, base);
    mcpwm_del_generator(mcpwm_motor->gena);
    mcpwm_del_generator(mcpwm_motor->genb);
    mcpwm_del_comparator(mcpwm_motor->cmpa);
    mcpwm_del_comparator(mcpwm_motor->cmpb);
    mcpwm_del_operator(mcpwm_motor->oper);
    mcpwm_del_timer(mcpwm_motor->timer);
    free(mcpwm_motor);
    return ESP_OK;
}

static esp_err_t bdc_motor_new_mcpwm_device(const bdc_motor_config_t *motor_Konfigurasi, const bdc_motor_mcpwm_config_t *mcpwm_Konfigurasi, bdc_motor_handle_t *hasilBalik_Motor)
{
    bdc_motor_mcpwm_obj *mcpwm_motor = NULL;
    esp_err_t hasilBalik = ESP_OK;

    // mcpwm timer
    mcpwm_timer_config_t timer_config = {
        .group_id = mcpwm_Konfigurasi->group_id,
        .clk_src = MCPWM_TIMER_CLK_SRC_DEFAULT,
        .resolution_hz = mcpwm_Konfigurasi->resolution_hz,
        .count_mode = MCPWM_TIMER_COUNT_MODE_UP,
        .period_ticks = mcpwm_Konfigurasi->resolution_hz / motor_Konfigurasi->pwm_freq_hz,
    };

    mcpwm_operator_config_t operator_config = {
        .group_id = mcpwm_Konfigurasi->group_id,
    };

    mcpwm_comparator_config_t comparator_config = {
      .flags = {
        .update_cmp_on_tez = true,
      }
    };

    mcpwm_generator_config_t generator_Konfigurasi = {
        .gen_gpio_num = (int)motor_Konfigurasi->pwma_gpio_num,
    };

    ESP_GOTO_ON_FALSE(motor_Konfigurasi && mcpwm_Konfigurasi && hasilBalik_Motor, ESP_ERR_INVALID_ARG, galat, TAG, "invalid argument");

    mcpwm_motor = (bdc_motor_mcpwm_obj*)calloc(1, sizeof(bdc_motor_mcpwm_obj));
    ESP_GOTO_ON_FALSE(mcpwm_motor, ESP_ERR_NO_MEM, galat, TAG, "no mem for rmt motor");

    ESP_GOTO_ON_ERROR(mcpwm_new_timer(&timer_config, &mcpwm_motor->timer), galat, TAG, "create MCPWM timer failed");

    ESP_GOTO_ON_ERROR(mcpwm_new_operator(&operator_config, &mcpwm_motor->oper), galat, TAG, "create MCPWM operator failed");

    ESP_GOTO_ON_ERROR(mcpwm_operator_connect_timer(mcpwm_motor->oper, mcpwm_motor->timer), galat, TAG, "connect timer and operator failed");

    ESP_GOTO_ON_ERROR(mcpwm_new_comparator(mcpwm_motor->oper, &comparator_config, &mcpwm_motor->cmpa), galat, TAG, "create comparator failed");
    ESP_GOTO_ON_ERROR(mcpwm_new_comparator(mcpwm_motor->oper, &comparator_config, &mcpwm_motor->cmpb), galat, TAG, "create comparator failed");

    // Tetapkan nilai pembanding awal untuk kedua komparator
    mcpwm_comparator_set_compare_value(mcpwm_motor->cmpa, 0);
    mcpwm_comparator_set_compare_value(mcpwm_motor->cmpb, 0);

    ESP_GOTO_ON_ERROR(mcpwm_new_generator(mcpwm_motor->oper, &generator_Konfigurasi, &mcpwm_motor->gena), galat, TAG, "create generator failed");
    generator_Konfigurasi.gen_gpio_num = motor_Konfigurasi->pwmb_gpio_num;
    ESP_GOTO_ON_ERROR(mcpwm_new_generator(mcpwm_motor->oper, &generator_Konfigurasi, &mcpwm_motor->genb), galat, TAG, "create generator failed");

    mcpwm_generator_set_action_on_timer_event(mcpwm_motor->gena,
      MCPWM_GEN_TIMER_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, MCPWM_TIMER_EVENT_EMPTY, MCPWM_GEN_ACTION_HIGH));
    mcpwm_generator_set_action_on_compare_event(mcpwm_motor->gena,
      MCPWM_GEN_COMPARE_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, mcpwm_motor->cmpa, MCPWM_GEN_ACTION_LOW));
    mcpwm_generator_set_action_on_timer_event(mcpwm_motor->genb,
      MCPWM_GEN_TIMER_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, MCPWM_TIMER_EVENT_EMPTY, MCPWM_GEN_ACTION_HIGH));
    mcpwm_generator_set_action_on_compare_event(mcpwm_motor->genb,
      MCPWM_GEN_COMPARE_EVENT_ACTION(MCPWM_TIMER_DIRECTION_UP, mcpwm_motor->cmpb, MCPWM_GEN_ACTION_LOW));

    mcpwm_motor->base.enable = bdc_motor_mcpwm_enable;
    mcpwm_motor->base.disable = bdc_motor_mcpwm_disable;
    mcpwm_motor->base.forward = bdc_motor_mcpwm_forward;
    mcpwm_motor->base.reverse = bdc_motor_mcpwm_reverse;
    mcpwm_motor->base.coast = bdc_motor_mcpwm_coast;
    mcpwm_motor->base.brake = bdc_motor_mcpwm_brake;
    mcpwm_motor->base.set_speed = bdc_motor_mcpwm_set_speed;
    mcpwm_motor->base.del = bdc_motor_mcpwm_del;
    *hasilBalik_Motor = &mcpwm_motor->base;
    return ESP_OK;

galat:
    if (mcpwm_motor) {
        if (mcpwm_motor->gena) {
            mcpwm_del_generator(mcpwm_motor->gena);
        }
        if (mcpwm_motor->genb) {
            mcpwm_del_generator(mcpwm_motor->genb);
        }
        if (mcpwm_motor->cmpa) {
            mcpwm_del_comparator(mcpwm_motor->cmpa);
        }
        if (mcpwm_motor->cmpb) {
            mcpwm_del_comparator(mcpwm_motor->cmpb);
        }
        if (mcpwm_motor->oper) {
            mcpwm_del_operator(mcpwm_motor->oper);
        }
        if (mcpwm_motor->timer) {
            mcpwm_del_timer(mcpwm_motor->timer);
        }
        free(mcpwm_motor);
    }
    return hasilBalik;
}


// https://github.com/espressif/idf-extra-components/blob/master/bdc_motor/src/bdc_motor.c

static esp_err_t bdc_motor_enable(bdc_motor_handle_t motor)
{
    ESP_RETURN_ON_FALSE(motor, ESP_ERR_INVALID_ARG, TAG, "invalid argument");
    return motor->enable(motor);
}

static esp_err_t bdc_motor_disable(bdc_motor_handle_t motor)
{
    ESP_RETURN_ON_FALSE(motor, ESP_ERR_INVALID_ARG, TAG, "invalid argument");
    return motor->disable(motor);
}

static esp_err_t bdc_motor_set_speed(bdc_motor_handle_t motor, uint32_t speed)
{
    ESP_RETURN_ON_FALSE(motor, ESP_ERR_INVALID_ARG, TAG, "invalid argument");
    return motor->set_speed(motor, speed);
}

static esp_err_t bdc_motor_forward(bdc_motor_handle_t motor)
{
    ESP_RETURN_ON_FALSE(motor, ESP_ERR_INVALID_ARG, TAG, "invalid argument");
    return motor->forward(motor);
}

static esp_err_t bdc_motor_reverse(bdc_motor_handle_t motor)
{
    ESP_RETURN_ON_FALSE(motor, ESP_ERR_INVALID_ARG, TAG, "invalid argument");
    return motor->reverse(motor);
}

static esp_err_t bdc_motor_coast(bdc_motor_handle_t motor)
{
    ESP_RETURN_ON_FALSE(motor, ESP_ERR_INVALID_ARG, TAG, "invalid argument");
    return motor->coast(motor);
}

esp_err_t bdc_motor_brake(bdc_motor_handle_t motor)
{
    ESP_RETURN_ON_FALSE(motor, ESP_ERR_INVALID_ARG, TAG, "invalid argument");
    return motor->brake(motor);
}

static esp_err_t bdc_motor_del(bdc_motor_handle_t motor)
{
    ESP_RETURN_ON_FALSE(motor, ESP_ERR_INVALID_ARG, TAG, "invalid argument");
    return motor->del(motor);
}

/************************* s60sc kode gubahan *************************/

#define MCPWM_TIMER_HZ 100000 
static bdc_motor_handle_t BDCmotor[6] = {NULL, NULL, NULL, NULL, NULL, NULL}; // maksimal 6 motor
bool gunakanBDC = false;
int motorBalikPin;
int motorMajuPin;
int motorBalikPinR;
int motorMajuPinR;
int pwmFrekuensi = 50;
bool lintasanKemudi = false;

static bool prepBDCmotor(int kelompokId, int motorId, int pwmAgpio, int pwmBgpio) {
  bdc_motor_config_t BDCmotorConfig = {
      .pwma_gpio_num = (uint32_t)pwmAgpio, // patok maju 
      .pwmb_gpio_num = (uint32_t)pwmBgpio, // pin terbalik
      .pwm_freq_hz = (uint32_t)pwmFrekuensi,
  };
  bdc_motor_mcpwm_config_t BDCmcpwmConfig = {
      .group_id = kelompokId, // Nomor perifer MCPWM (0, 1)
      .resolution_hz = MCPWM_TIMER_HZ,
  };
  esp_err_t hasilOperasi = bdc_motor_new_mcpwm_device(&BDCmotorConfig, &BDCmcpwmConfig, &BDCmotor[motorId]);
  if (hasilOperasi == ESP_OK) hasilOperasi = bdc_motor_enable(BDCmotor[motorId]);
  if (hasilOperasi == ESP_OK) LOG_INF("Initialising MCPWM unit %d, motor %d, using pins %d, %d", kelompokId, motorId, pwmAgpio, pwmBgpio);
  else LOG_ERR("%s", espErrMsg(hasilOperasi));
  return hasilOperasi == ESP_OK ? true : false;
}

static void motorDirection(uint32_t kerjaKetukan, int motorId, bool goMaju) {
  if (kerjaKetukan > 0) {
    // Atur arah
    goMaju ? bdc_motor_forward(BDCmotor[motorId]) : bdc_motor_reverse(BDCmotor[motorId]);
  }
  // Atur kecepatan
  bdc_motor_set_speed(BDCmotor[motorId], kerjaKetukan);
}

void motorSpeed(int kecepatanNilaiSingkat, bool kiriMotor) {
  // kecepatanNilaiSingkat adalah siklus tugas yang ditandatangani, konversi ke unsigned uint32_t tugas ticks
  if (abs(kecepatanNilaiSingkat) < minimumKerjaSiklus) kecepatanNilaiSingkat = 0;
  uint32_t kerjaKetukan = abs(kecepatanNilaiSingkat) * MCPWM_TIMER_HZ / pwmFrekuensi / 100;
  if (kiriMotor) {
    // kiri kemudi motor atau semua arah motorik
    if (motorBalikPin > 0 && kecepatanNilaiSingkat < 0) motorDirection(kerjaKetukan, 0, false); 
    else if (motorMajuPin > 0) motorDirection(kerjaKetukan, 0, true);
  } else {
    // kemudi motor kanan
    if (motorBalikPinR > 0 && kecepatanNilaiSingkat < 0) motorDirection(kerjaKetukan, 1, false); 
    else if (motorMajuPinR > 0) motorDirection(kerjaKetukan, 1, true);
  }
}

static inline int clampValue(int value, int nilaiMaksimum) {
  // nilai klem ke jangkauan yang diijinkan
  return value > nilaiMaksimum ? nilaiMaksimum : (value < -nilaiMaksimum ? -nilaiMaksimum : value);
}

void trackSteeering(int kendaliNilaiSingkat, bool pengarah) {
  // Sesuaikan kecepatan motor kiri dan kanan dengan laju dan sudut kemudi
  // steering = true ? controlVal = steer angle : controlVal = speed change
  static int penggerakKecepatan = 0; // -ve untuk terbalik
  static int kemudiSudut = 0; // -ve untuk belok kiri
  pengarah ? kemudiSudut = kendaliNilaiSingkat - tengahServo : penggerakKecepatan = kendaliNilaiSingkat;
  int belokKecepatan = (clampValue(kemudiSudut, maksimumKemudiSudut) * maksimumBelokKecepatan / 2) / maksimumKemudiSudut; 
  if (penggerakKecepatan < 0) belokKecepatan = 0 - belokKecepatan;
  motorSpeed(clampValue(penggerakKecepatan + belokKecepatan, maksimumKerjaSiklus)); // left
  motorSpeed(clampValue(penggerakKecepatan - belokKecepatan, maksimumKerjaSiklus), false); //right
}

void prepMotors() {
  if (gunakanBDC) {
    if (motorMajuPin > 0) {
      prepBDCmotor(0, 0, motorMajuPin, motorBalikPin);
      if (lintasanKemudi) prepBDCmotor(0, 1, motorMajuPinR, motorBalikPinR);
    } else LOG_WRN("BDC motor pins not defined");
  }
}

#endif
