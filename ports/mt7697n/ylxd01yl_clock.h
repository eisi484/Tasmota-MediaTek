// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
namespace ylxd01yl {
inline int parseMinute(const char* s, int len) {
  if (!s || len!=5 || s[2]!=':') return -1;
  for (int i=0;i<5;i++) if (i!=2 && (s[i]<'0' || s[i]>'9')) return -1;
  int h=(s[0]-'0')*10+s[1]-'0', m=(s[3]-'0')*10+s[4]-'0';
  return h<24 && m<60 ? h*60+m : -1;
}
inline bool isNight(unsigned minute, unsigned from, unsigned until) {
  return from<until ? minute>=from && minute<until : minute>=from || minute<until;
}
}
