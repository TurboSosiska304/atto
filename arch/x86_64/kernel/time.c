/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/io.h>
#include <atto/time.h>

#include <stdbool.h>
#include <stdint.h>

#define CMOS_ADDRESS 0x70
#define CMOS_DATA 0x71

#define CMOS_REG_SECONDS 0x00
#define CMOS_REG_MINUTES 0x02
#define CMOS_REG_HOURS 0x04
#define CMOS_REG_DAY 0x07
#define CMOS_REG_MONTH 0x08
#define CMOS_REG_YEAR 0x09
#define CMOS_REG_STATUS_A 0x0a
#define CMOS_REG_STATUS_B 0x0b
#define CMOS_REG_CENTURY 0x32

static uint8_t cmos_read(uint8_t reg) {
  outb(CMOS_ADDRESS, reg);
  return inb(CMOS_DATA);
}

static uint8_t bcd_to_binary(uint8_t value) {
  return (uint8_t)((value & 0x0f) + ((value >> 4) * 10));
}

static int64_t days_from_civil(int year, int month, int day) {
  int era;
  int year_of_era;
  int day_of_year;
  int day_of_era;
  int adjusted_month;

  year -= month <= 2;
  era = (year >= 0 ? year : year - 399) / 400;
  year_of_era = year - era * 400;
  adjusted_month = month > 2 ? month - 3 : month + 9;
  day_of_year = (153 * adjusted_month + 2) / 5 + day - 1;
  day_of_era =
      year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
  return (int64_t)era * 146097 + day_of_era - 719468;
}

uint32_t time_now(void) {
  uint8_t second;
  uint8_t minute;
  uint8_t hour;
  uint8_t day;
  uint8_t month;
  uint8_t year;
  uint8_t century;
  uint8_t status;
  bool binary;
  bool twelve_hour;
  bool pm;
  int full_year;
  int64_t days;
  uint32_t spins = 100000;

  while ((cmos_read(CMOS_REG_STATUS_A) & 0x80U) != 0 && spins != 0)
    spins--;
  if (spins == 0)
    return 0;

  second = cmos_read(CMOS_REG_SECONDS);
  minute = cmos_read(CMOS_REG_MINUTES);
  hour = cmos_read(CMOS_REG_HOURS);
  day = cmos_read(CMOS_REG_DAY);
  month = cmos_read(CMOS_REG_MONTH);
  year = cmos_read(CMOS_REG_YEAR);
  century = cmos_read(CMOS_REG_CENTURY);
  status = cmos_read(CMOS_REG_STATUS_B);

  binary = (status & 0x04U) != 0;
  twelve_hour = (status & 0x02U) == 0;

  if (!binary) {
    second = bcd_to_binary(second);
    minute = bcd_to_binary(minute);
    pm = (hour & 0x80U) != 0;
    hour = bcd_to_binary((uint8_t)(hour & 0x7fU));
    day = bcd_to_binary(day);
    month = bcd_to_binary(month);
    year = bcd_to_binary(year);
    century = bcd_to_binary(century);
  } else {
    pm = (hour & 0x80U) != 0;
    hour &= 0x7fU;
  }

  if (twelve_hour) {
    if (hour == 12)
      hour = 0;
    if (pm)
      hour = (uint8_t)(hour + 12);
  }

  full_year = 2000 + year;
  if (century >= 19 && century <= 99)
    full_year = (int)century * 100 + year;

  if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 ||
      minute > 59 || second > 59)
    return 0;

  days = days_from_civil(full_year, month, day);
  if (days < 0)
    return 0;

  return (uint32_t)days * 86400U + (uint32_t)hour * 3600U +
         (uint32_t)minute * 60U + second;
}
