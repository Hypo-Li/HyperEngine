#include "Quadric.h"

#include <glm/glm.hpp>
#include <algorithm>
#include <cassert>
#include <cmath>

namespace hyp::ed
{
    namespace
    {
        double3 multiply(const double m[3][3], double3 p)
        {
            return {glm::dot(double3(m[0][0], m[0][1], m[0][2]), p),
                glm::dot(double3(m[1][0], m[1][1], m[1][2]), p),
                glm::dot(double3(m[2][0], m[2][1], m[2][2]), p)};
        }

        void outer(double m[3][3], double3 v, double scale)
        {
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    m[i][j] += scale * v[i] * v[j];
        }

        bool solve(const double* matrix, const double* rhs, int n, double* result)
        {
            double a[4][5]{};
            for (int i = 0; i < n; ++i)
            {
                for (int j = 0; j < n; ++j) a[i][j] = matrix[i * n + j];
                a[i][n] = rhs[i];
            }
            for (int k = 0; k < n; ++k)
            {
                int pivot = k;
                for (int i = k + 1; i < n; ++i)
                    if (std::abs(a[i][k]) > std::abs(a[pivot][k])) pivot = i;
                if (!std::isfinite(a[pivot][k]) || std::abs(a[pivot][k]) < 1e-12) return false;
                for (int j = k; j <= n; ++j) std::swap(a[k][j], a[pivot][j]);
                for (int i = k + 1; i < n; ++i)
                {
                    double factor = a[i][k] / a[k][k];
                    for (int j = k; j <= n; ++j) a[i][j] -= factor * a[k][j];
                }
            }
            for (int i = n - 1; i >= 0; --i)
            {
                double v = a[i][n];
                for (int j = i + 1; j < n; ++j) v -= a[i][j] * result[j];
                result[i] = v / a[i][i];
                if (!std::isfinite(result[i])) return false;
            }
            return true;
        }

        double validError(double value) { return std::isfinite(value) && value > 0.0 ? value : 0.0; }
    }

    EdgeQuadric::EdgeQuadric(double3 p0, double3 p1, double w)
    {
        double3 edge = p1 - p0;
        double length = glm::length(edge);
        if (length < 1e-8) return;
        normal = edge / length;
        weight = w * length;
        for (int i = 0; i < 3; ++i) matrix[i][i] = weight;
        outer(matrix, normal, -weight);
    }

    EdgeQuadric::EdgeQuadric(double3 p0, double3 p1, double3 faceNormal, double w)
    {
        double3 edge = p1 - p0;
        normal = glm::cross(edge, faceNormal);
        double length = glm::length(normal);
        if (length < 1e-8) { normal = double3(0.0); return; }
        normal /= length;
        weight = w * glm::length(edge);
        outer(matrix, normal, weight);
    }

    Quadric::Quadric(double3 p)
    {
        for (int i = 0; i < 3; ++i) matrix[i][i] = 1.0;
        linear = -p;
        constant = glm::dot(p, p);
    }

    Quadric::Quadric(double3 n, double3 p)
    {
        for (int i = 0; i < 3; ++i) matrix[i][i] = 1.0;
        outer(matrix, n, -1.0);
        linear = -multiply(matrix, p);
        constant = -glm::dot(linear, p);
    }

    Quadric::Quadric(double3 p0, double3 p1, double3 p2)
    {
        double3 n = glm::cross(p2 - p0, p1 - p0);
        double length = glm::length(n);
        if (length < 1e-8) return;
        n /= length;
        area = length * 0.5;
        double d = -glm::dot(n, p0);
        outer(matrix, n, area);
        linear = area * d * n;
        constant = area * d * d;
    }

    void Quadric::zero() { *this = Quadric(); }
    Quadric& Quadric::operator+=(const Quadric& q)
    {
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) matrix[i][j] += q.matrix[i][j];
        linear += q.linear; constant += q.constant; area += q.area;
        return *this;
    }

    void Quadric::add(const EdgeQuadric& edge, double3 p)
    {
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) matrix[i][j] += edge.matrix[i][j];
        double dist = -glm::dot(edge.normal, p);
        linear += edge.weight * (-p - dist * edge.normal);
        constant += edge.weight * (glm::dot(p, p) - dist * dist);
    }

    double Quadric::evaluate(double3 p) const
    {
        return validError(glm::dot(p, multiply(matrix, p)) + 2.0 * glm::dot(p, linear) + constant);
    }

    AttributeQuadric::AttributeQuadric(size_t count) : attributeCount(count)
    {
        assert(count <= kMaxAttributes);
        std::fill_n(gradients.begin(), attributeCount, double3(0.0));
        std::fill_n(offsets.begin(), attributeCount, 0.0);
    }

    AttributeQuadric::AttributeQuadric(double3 p0, double3 p1, double3 p2, std::span<const float> a0,
        std::span<const float> a1, std::span<const float> a2, std::span<const float> weights)
        : attributeCount(weights.size())
    {
        assert(attributeCount <= kMaxAttributes);
        assert(a0.size() >= weights.size() && a1.size() >= weights.size() && a2.size() >= weights.size());
        double3 e1 = p1 - p0, e2 = p2 - p0;
        volumeNormal = glm::cross(e2, e1);
        double length = glm::length(volumeNormal);
        area = 0.5 * length;
        if (area < 1e-12) { zero(); return; }
        volumeOffset = -glm::dot(volumeNormal, p0);
        double3 n = volumeNormal / length;
        double dist = -glm::dot(n, p0);
        outer(matrix, n, area);
        linear = area * dist * n;
        constant = area * dist * dist;

        // Compute inverse of [e1; e2; n] once per triangle instead of solving per attribute.
        double3 c0 = glm::cross(e2, n);
        double3 c1 = glm::cross(n, e1);
        double det = glm::dot(e1, c0);
        double invDet = std::abs(det) > 1e-18 ? 1.0 / det : 0.0;
        double3 invCol0 = c0 * invDet;
        double3 invCol1 = c1 * invDet;

        for (size_t i = 0; i < weights.size(); ++i)
        {
            if (weights[i] == 0.0f)
            {
                gradients[i] = double3(0.0);
                offsets[i] = 0.0;
                continue;
            }
            double x0 = weights[i] * a0[i], x1 = weights[i] * a1[i], x2 = weights[i] * a2[i];
            if (!std::isfinite(x0)) x0 = 0.0;
            if (!std::isfinite(x1)) x1 = 0.0;
            if (!std::isfinite(x2)) x2 = 0.0;
            double3 grad = invCol0 * (x1 - x0) + invCol1 * (x2 - x0);
            double d = x0 - glm::dot(grad, p0);
            outer(matrix, grad, area);
            linear += area * d * grad;
            constant += area * d * d;
            gradients[i] = area * grad;
            offsets[i] = area * d;
        }
    }

    void AttributeQuadric::zero()
    {
        Quadric::zero();
        std::fill_n(gradients.begin(), attributeCount, double3(0.0));
        std::fill_n(offsets.begin(), attributeCount, 0.0);
        volumeNormal = double3(0.0); volumeOffset = 0.0;
    }

    void AttributeQuadric::add(const AttributeQuadric& q)
    {
        assert(attributeCount == q.attributeCount);
        Quadric::operator+=(q);
        volumeNormal += q.volumeNormal; volumeOffset += q.volumeOffset;
        for (size_t i = 0; i < attributeCount; ++i) { gradients[i] += q.gradients[i]; offsets[i] += q.offsets[i]; }
    }

    void AttributeQuadric::rebase(double3 p, std::span<const float> attrs, std::span<const float> weights)
    {
        assert(attrs.size() >= attributeCount && weights.size() >= attributeCount);
        if (area < 1e-12) return;
        double dist = -glm::dot(volumeNormal, p), half = 0.25 * dist / area;
        linear = half * volumeNormal; constant = half * dist; volumeOffset = dist;
        for (size_t i = 0; i < attributeCount; ++i)
        {
            if (weights[i] == 0.0f) continue;
            double d = weights[i] * attrs[i] - glm::dot(gradients[i], p) / area;
            offsets[i] = d * area; linear += d * gradients[i]; constant += d * offsets[i];
        }
    }

    void AttributeQuadric::add(const AttributeQuadric& q, double3 p, std::span<const float> attrs, std::span<const float> weights)
    {
        if (q.area < 1e-12) return;
        AttributeQuadric copy = q; copy.rebase(p, attrs, weights); add(copy);
    }

    double AttributeQuadric::evaluate(double3 p, std::span<const float> attrs, std::span<const float> weights) const
    {
        assert(attrs.size() >= attributeCount && weights.size() >= attributeCount);
        double value = glm::dot(p, multiply(matrix, p)) + 2.0 * glm::dot(p, linear) + constant;
        for (size_t i = 0; i < attributeCount; ++i)
        {
            double s = weights[i] * attrs[i];
            value += s * (area * s - 2.0 * (glm::dot(p, gradients[i]) + offsets[i]));
        }
        return validError(value);
    }

    double AttributeQuadric::calcAttributesAndEvaluate(double3 p, std::span<float> attrs, std::span<const float> weights) const
    {
        assert(attrs.size() >= attributeCount && weights.size() >= attributeCount);
        double value = glm::dot(p, multiply(matrix, p)) + 2.0 * glm::dot(p, linear) + constant;
        if (area < 1e-12) return validError(value);
        for (size_t i = 0; i < attributeCount; ++i)
        {
            if (weights[i] == 0.0f) continue;
            double pgd = glm::dot(p, gradients[i]) + offsets[i];
            double s = pgd / area;
            attrs[i] = static_cast<float>(s / weights[i]);
            value -= pgd * s;
        }
        return validError(value);
    }

    void QuadricOptimizer::addQuadric(const Quadric& q)
    {
        double oldArea = sum.area; sum += q; sum.area = oldArea;
    }

    void QuadricOptimizer::addQuadric(const AttributeQuadric& q)
    {
        if (q.area < 1e-8) return;
        sum += q; volumeNormal += q.volumeNormal; volumeOffset += q.volumeOffset;
        for (size_t i = 0; i < q.attributeCount; ++i)
        {
            outer(product, q.gradients[i], 1.0);
            gradientOffset += q.offsets[i] * q.gradients[i];
        }
    }

    bool QuadricOptimizer::system(double m[3][3], double3& rhs) const
    {
        if (sum.area < 1e-12) return false;
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) m[i][j] = sum.matrix[i][j] - product[i][j] / sum.area;
        rhs = gradientOffset / sum.area - sum.linear;
        return true;
    }

    bool QuadricOptimizer::optimize(float3& position) const
    {
        double m[3][3], x[3]{}; double3 rhs;
        if (!system(m, rhs) || !solve(&m[0][0], &rhs[0], 3, x)) return false;
        position = float3(x[0], x[1], x[2]); return true;
    }

    bool QuadricOptimizer::optimizeVolume(float3& position) const
    {
        double m[3][3]; double3 rhs;
        if (!system(m, rhs) || glm::dot(volumeNormal, volumeNormal) <= 1e-12) return false;
        double a[16] = {m[0][0],m[0][1],m[0][2],volumeNormal.x, m[1][0],m[1][1],m[1][2],volumeNormal.y,
            m[2][0],m[2][1],m[2][2],volumeNormal.z, volumeNormal.x,volumeNormal.y,volumeNormal.z,0.0};
        double b[4] = {rhs.x,rhs.y,rhs.z,-volumeOffset}, x[4]{};
        if (!solve(a, b, 4, x)) return false;
        position = float3(x[0], x[1], x[2]); return true;
    }

    bool QuadricOptimizer::optimizeLinear(float3 p0f, float3 p1f, float3& position) const
    {
        double m[3][3]; double3 rhs;
        if (!system(m, rhs)) return false;
        double3 p0(p0f), p1(p1f), m0 = multiply(m, p0), delta = multiply(m, p1) - m0, b = rhs - m0;
        double sq = glm::dot(delta, delta);
        if (sq < 1e-16) return false;
        double t = glm::dot(delta, b) / sq, nsq = glm::dot(volumeNormal, volumeNormal);
        if (nsq > 1e-12)
        {
            double n0 = glm::dot(volumeNormal, p0), nd = glm::dot(volumeNormal, p1) - n0;
            double xx = sq + nd * nd, xy = glm::dot(delta, volumeNormal), det = xx * nsq - xy * xy;
            if (std::abs(det) > 1e-16)
                t = (nsq * (glm::dot(delta, b) - (volumeOffset + n0) * nd) - xy * glm::dot(volumeNormal, b)) / det;
        }
        t = std::clamp(t, 0.0, 1.0);
        position = float3(p0 * (1.0 - t) + p1 * t); return true;
    }
}
