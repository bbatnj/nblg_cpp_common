#pragma once

#include <unordered_map>

namespace nblg {

class PosMgr {
  public:
    void reset() {
      posByInstr.clear();
    }

    double update(nblg::InstrId instr, nblg::SideSgn side, double qty) {
      auto it = posByInstr.find(instr);
      double netQty = side == nblg::SideSgn::BUY? qty : -1 * qty;
      if (it == posByInstr.end()) {
        posByInstr[instr] = netQty;
        return netQty;
      } else {
        it->second += netQty;
        return it->second;
      }
    }

    const std::unordered_map<nblg::InstrId, double>& get() const {
      return posByInstr;
    }

  private:
    std::unordered_map<nblg::InstrId, double> posByInstr;
};

} // end namespace nblg
