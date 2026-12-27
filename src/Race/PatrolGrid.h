#pragma once
#include <glm/glm.hpp>
#include <vector>
#include <algorithm>
#include <cmath>

namespace OpenNFS {
    // Reserve both approaches to the start, including roads that double back
    // within detection range. Measure metres, independent of road row density.
    struct PatrolGrid {
        std::vector<float> distance;
        std::vector<glm::vec3> occupied;
        glm::vec3 start;
        float gap, radius;
        template<class Road> explicit PatrolGrid(Road const &road) : distance(road.size()+1), start(road.front().position) {
            float farthest = 0;
            for (std::size_t i=0; i<road.size(); ++i) {
                distance[i+1] = distance[i] + glm::distance(road[i].position, road[(i+1)%road.size()].position);
                farthest = std::max(farthest, glm::distance(start, road[i].position));
            }
            gap = std::min(850.f, distance.back() * .19f);
            radius = std::min(400.f, farthest * .55f);
        }
        bool Clear(unsigned row, glm::vec3 position) const {
            return distance[row] >= gap && distance.back()-distance[row] >= gap &&
                   glm::distance(position,start) >= radius;
        }
        template<class Road> unsigned Pick(Road const &road, unsigned slot, unsigned count) {
            float const wanted = gap + (distance.back()-2*gap)*(slot+.5f)/count;
            unsigned best = 0;
            float score = 1e30f;
            for (unsigned i=0; i<road.size(); ++i) {
                float cost = std::abs(distance[i]-wanted) +
                    (Clear(i,road[i].position) ? 0.f : 1e6f - glm::distance(road[i].position,start));
                for (auto const &other : occupied)
                    cost += 100.f * std::max(0.f, 80.f - glm::distance(other,road[i].position));
                if (cost < score) { score = cost; best = i; }
            }
            occupied.push_back(road[best].position);
            return best;
        }
    };
}
