#pragma once
#include <cmath>

namespace OpenNFS {
    struct MenuActions {
        bool up{}, down{}, left{}, right{}, accept{}, back{};
    };

    // One action per frame. Require neutral after connecting or changing screens.
    class MenuPad {
      public:
        MenuActions Poll(MenuActions buttons, float x, float y, double now) {
            float const ax = std::abs(x), ay = std::abs(y);
            if (!armed) {
                armed = !buttons.up && !buttons.down && !buttons.left && !buttons.right &&
                        !buttons.accept && !buttons.back && ax < .35f && ay < .35f;
                return {};
            }
            bool const accept = buttons.accept && !wasAccept;
            bool const back = buttons.back && !wasBack;
            wasAccept = buttons.accept;
            wasBack = buttons.back;
            if (buttons.accept || buttons.back) {
                direction = None;
                return {.accept = accept && !buttons.back, .back = back};
            }

            Direction next = None;
            if (buttons.up || buttons.down || buttons.left || buttons.right) {
                if (buttons.up != buttons.down) next = buttons.up ? Up : Down;
                else if (buttons.left != buttons.right) next = buttons.left ? Left : Right;
            } else {
                // Keep the dominant axis stable near diagonals and around the dead zone.
                if ((direction == Up && y < -.35f) || (direction == Down && y > .35f)) {
                    if (ay + .15f >= ax) next = direction;
                } else if ((direction == Left && x < -.35f) || (direction == Right && x > .35f)) {
                    if (ax + .15f >= ay) next = direction;
                }
                if (next == None) {
                    if (ay >= ax && ay >= .55f) next = y < 0 ? Up : Down;
                    else if (ax >= .55f) next = x < 0 ? Left : Right;
                }
            }
            bool const changed = next != direction;
            direction = next;
            if (next == None || (!changed && now < repeatAt)) return {};
            repeatAt = now + (changed ? .38 : .10);
            return {next == Up, next == Down, next == Left, next == Right};
        }

      private:
        enum Direction { None, Up, Down, Left, Right };
        Direction direction{None};
        double repeatAt{};
        bool armed{}, wasAccept{}, wasBack{};
    };
}
