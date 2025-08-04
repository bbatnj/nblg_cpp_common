#pragma once

#define DEFAULT_COPY_AND_ASSIGN(Class) \
  Class(const Class& rhs) = default; \
  Class& operator=(const Class& rhs) = default

#define DELETE_COPY_AND_ASSIGN(Class) \
  Class(const Class& rhs) = delete; \
  Class& operator=(const Class& rhs) = delete

#define DEFAULT_MOVE_AND_ASSIGN(Class) \
  Class(Class&& rhs) = default; \
  Class& operator=(Class&& rhs) = default

#define DELETE_MOVE_AND_ASSIGN(Class) \
  Class(Class&& rhs) = delete; \
  Class& operator=(Class&& rhs) = delete

