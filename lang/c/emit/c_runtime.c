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

#include "c_runtime.h"

/* String operations */

char* alang_str_concat(const char* a, const char* b) {
  size_t len_a = strlen(a);
  size_t len_b = strlen(b);
  char* result = (char*)malloc(len_a + len_b + 1);
  if (result == NULL) {
    fprintf(stderr, "Error: Memory allocation failed in alang_str_concat\n");
    exit(1);
  }
  strcpy(result, a);
  strcat(result, b);
  return result;
}

char* alang_str_from_int(int val) {
  char* result = (char*)malloc(32);
  if (result == NULL) {
    fprintf(stderr, "Error: Memory allocation failed in alang_str_from_int\n");
    exit(1);
  }
  snprintf(result, 32, "%d", val);
  return result;
}

char* alang_str_from_float(double val) {
  char* result = (char*)malloc(64);
  if (result == NULL) {
    fprintf(stderr, "Error: Memory allocation failed in alang_str_from_float\n");
    exit(1);
  }
  snprintf(result, 64, "%.15g", val);
  return result;
}

void alang_str_free(char* str) {
  if (str != NULL) {
    free(str);
  }
}

/* I/O helpers */

void alang_print_int(int val) {
  printf("%d", val);
}

void alang_print_float(double val) {
  printf("%.15g", val);
}

void alang_print_str(const char* val) {
  printf("%s", val);
}

void alang_print_bool(int val) {
  printf("%s", val ? "true" : "false");
}

void alang_print_newline(void) {
  printf("\n");
}

void alang_read_int(int* var) {
  scanf("%d", var);
}

void alang_read_float(double* var) {
  scanf("%lf", var);
}

void alang_read_str(char* buf, int max_len) {
  scanf("%s", buf);
}