//
// Created by bb on 10/4/25.
//
#pragma once
#include "Utilities.h"


namespace nblg {

class IL2Book {
public:
  virtual ~IL2Book() = default;

  virtual void onLevel(const BookDepth &data) = 0; //true -> new book built

  virtual bool isValid() const = 0;

  virtual double getRefPrice() const = 0;

  virtual double getTickSize() const = 0;

  virtual double getBidQtyByPx(double px) const = 0;

  virtual double getAskQtyByPx(double px) const = 0;

  virtual double getBidQty(int offset) const = 0;

  virtual double getAskQty(int offset) const = 0;

  virtual double getBidPx(int offset) const = 0;

  virtual double getAskPx(int offset) const = 0;
};

// Interface for Level 2 Book Builder
class IL2BookBuilder {
public:
  virtual ~IL2BookBuilder() = default;

  // Add relevant methods mimicking the functionality of L2BookBuilder
  virtual bool isBuildingInProgress() const =0;
  virtual bool onDepth(const BookDepth &depth) = 0;
  virtual const std::shared_ptr<IL2Book> getBook() const =0;
};

}