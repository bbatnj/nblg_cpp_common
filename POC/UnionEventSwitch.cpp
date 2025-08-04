#include <iostream>
#include <vector>

struct EventA {
  int a;
};

struct EventB {
  double b0;
  double b1;
};

struct EventC {
  double c0;
  double c1;
  double c2;
};

// struct Event {
//   constexpr uint8_t BaseType = 0;
//   uint8_t type;
//   union {
//     EventA eventA;
//     EventB eventB;
//     EventC eventC;
//   };
// };
// 
// using ProcessFunc = void (*)(const Event&);

struct Event {
  enum class Type {
    A,
    B,
    C,
  };

  Type type;
  union {
    EventA eventA;
    EventB eventB;
    EventC eventC;
  };
};

void process(const EventA& a) {
  std::cout << "process typeA: "
    << a.a
    << "\n";
}

void process(const EventB& b) {
  std::cout << "process typeB: " << b.b0 << " " << b.b1 << "\n";  
}

void process(const EventC& c) {
  std::cout << "process typeC: " << c.c0 << " " << c.c1 << " " << c.c2 << "\n";
}

void on_recv(const Event& event) {
  switch (event.type) {
  case Event::Type::A:
    process(event.eventA);
    break;
  case Event::Type::B:
    process(event.eventB);
    break;
  case Event::Type::C:
    process(event.eventC);
    break;
  }
}

int main() {
  // ProcessFunc arr[16] = {
  //   process_typeA,
  //   process_typeB,
  //   process_typeC,
  // };
  EventA a = {5};
  EventB b = {6.1, 6.2};
  EventC c = {7.1, 7.2, 7.3};
  std::vector<Event> events = {
    Event{.type=Event::Type::A, .eventA=a},
    Event{.type=Event::Type::B, .eventB=b},
    Event{.type=Event::Type::C, .eventC=c},
  };
  for (const auto& event : events) {
    on_recv(event);
  }

  return 0;
}

