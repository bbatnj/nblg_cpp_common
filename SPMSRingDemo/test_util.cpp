#include <cmath>
#include <iostream>

static int Log2(int n) {
  int exp = 0;
  while (n >>= 1) exp++;
  return exp;
}

static int log2i(int n) {
  return sizeof(int) * 8 - __builtin_clz(n) - 1;
}

static int Power2(int exp) {
  return 1 << exp;
}

static int MakePowerOf2(int n) {
  int exp = Log2(n);
  int power = Power2(exp);
  if (power < n) power <<= 1;
  return power;
}

int ceil2i(int n) {
  // n must > 1
  // TODO: consider c++20 std::bit_ceil
  return 1 << (64 - __builtin_clzl(n - 1));
}

void calc(int i) {
  std::cout << "i=" << i
    << " Log2=" << Log2(i) << " log2i=" << log2i(i) << " log2=" << (int)std::log2(i)
    << " MakePowerOf2=" << MakePowerOf2(i) << " ceil2=" << ceil2i(i)
    << "\n";
}

int main() {
  for (int i = 1; i <= 32; ++i) {
    calc(i);
  }
  int x = 512 * 1024 * 1024;
  calc(x - 1);
  calc(x);
  calc(x + 1);
}

