#pragma once

#include "core/InputContext.hpp"
#include "core/PlacedBlock.hpp"
#include "verifier/VerificationReport.hpp"

#include <vector>

namespace verifier {

// Проверка корректности размещения: пересечения, границы, сетка, повороты, HPWL
class PlacementVerifier {
public:
    PlacementVerifier() = default;
    ~PlacementVerifier() = default;

    VerificationReport verify(
        const core::InputContext& context,
        const std::vector<core::PlacedBlock>& blocks,
        double claimed_hpwl) const;

    bool is_geometrically_valid(
        const core::InputContext& context,
        const std::vector<core::PlacedBlock>& blocks) const;

private:
    static constexpr double kEpsilon = 1e-7;

    void check_overlaps(
        const std::vector<core::PlacedBlock>& blocks,
        VerificationReport& report) const;

    void check_boundaries_and_grid(
        const core::InputContext& context,
        const std::vector<core::PlacedBlock>& blocks,
        VerificationReport& report) const;

    void check_rotations(
        const core::InputContext& context,
        const std::vector<core::PlacedBlock>& blocks,
        VerificationReport& report) const;

    void check_completeness(
        size_t expected_count,
        const std::vector<core::PlacedBlock>& blocks,
        VerificationReport& report) const;

    double compute_independent_hpwl(
        const core::InputContext& context,
        const std::vector<core::PlacedBlock>& blocks) const;
};

} // namespace verifier
