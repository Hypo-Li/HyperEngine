#pragma once

#include <Core/Math/Vector.h>
#include <array>
#include <cstddef>
#include <span>

namespace hyp::ed
{
    struct EdgeQuadric
    {
        double3 normal{0.0};
        double weight = 0.0;
        double matrix[3][3]{};
        EdgeQuadric() = default;
        EdgeQuadric(double3 p0, double3 p1, double weight);
        EdgeQuadric(double3 p0, double3 p1, double3 faceNormal, double weight);
    };

    struct Quadric
    {
        double matrix[3][3]{};
        double3 linear{0.0};
        double constant = 0.0;
        double area = 0.0;

        Quadric() = default;
        explicit Quadric(double3 point);
        Quadric(double3 direction, double3 point);
        Quadric(double3 p0, double3 p1, double3 p2);
        void zero();
        Quadric& operator+=(const Quadric& other);
        void add(const EdgeQuadric& edge, double3 point);
        double evaluate(double3 point) const;
    };

    struct AttributeQuadric : Quadric
    {
        static constexpr size_t kMaxAttributes = 24;
        size_t attributeCount = 0;
        std::array<double3, kMaxAttributes> gradients;
        std::array<double, kMaxAttributes> offsets;
        double3 volumeNormal{0.0};
        double volumeOffset = 0.0;

        explicit AttributeQuadric(size_t count = 0);
        AttributeQuadric(double3 p0, double3 p1, double3 p2,
            std::span<const float> a0, std::span<const float> a1,
            std::span<const float> a2, std::span<const float> weights);
        void zero();
        void add(const AttributeQuadric& other);
        void rebase(double3 point, std::span<const float> attributes, std::span<const float> weights);
        void add(const AttributeQuadric& other, double3 point, std::span<const float> attributes, std::span<const float> weights);
        double evaluate(double3 point, std::span<const float> attributes, std::span<const float> weights) const;
        double calcAttributesAndEvaluate(double3 point, std::span<float> attributes, std::span<const float> weights) const;
    };

    class QuadricOptimizer
    {
    public:
        void addQuadric(const Quadric& quadric);
        void addQuadric(const AttributeQuadric& quadric);
        bool optimize(float3& position) const;
        bool optimizeVolume(float3& position) const;
        bool optimizeLinear(float3 p0, float3 p1, float3& position) const;
    private:
        bool system(double matrix[3][3], double3& rhs) const;
        Quadric sum;
        double product[3][3]{};
        double3 gradientOffset{0.0};
        double3 volumeNormal{0.0};
        double volumeOffset = 0.0;
    };
}
