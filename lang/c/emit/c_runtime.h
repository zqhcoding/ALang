/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef __EMIT_C_RUNTIME_H__
#define __EMIT_C_RUNTIME_H__

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* String operations */
char *alang_str_concat(const char *a, const char *b);
char *alang_str_from_int(int val);
char *alang_str_from_float(double val);
void alang_str_free(char *str);

/* I/O helpers */
void alang_print_int(int val);
void alang_print_float(double val);
void alang_print_str(const char *val);
void alang_print_bool(int val);
void alang_print_newline(void);

void alang_read_int(int *var);
void alang_read_float(double *var);
void alang_read_str(char *buf, int max_len);

#endif  // __EMIT_C_RUNTIME_H__