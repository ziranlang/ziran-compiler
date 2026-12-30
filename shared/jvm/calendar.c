/* Use the same proleptic Gregorian conversion as the shared time module. */
#include "../../../../modules/time/gregorian.h"

double java_epoch(double year, double month, double day) {
  return ziran_days_from_civil(year, (int)month, day);
}

double java_civil(double days) {
  return ziran_calendar_date(days);
}

double java_month_length(double year, double month) {
  return ziran_days_in_month((int)year, (int)month);
}
