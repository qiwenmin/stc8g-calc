#pragma once

void fmt_value(float v);   /* 工程计数法：符号+4 位有效数字+指数符号+两位指数（指数为 3 的倍数） */
void fmt_value_full(float v);  /* 全精度（Fn 长按）：符号+7 位有效数字，隐藏指数 */
void fmt_str(__code const char *s);   /* 仅用于字符串字面量 */
