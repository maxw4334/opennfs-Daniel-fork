#pragma once

namespace OpenNFS::NFS4 {
    // Only observations from the aircraft itself can change visual contact.
    enum class AirEvent { Launch, Contact, Breach, Lost, Return, Reset };
    class AirSupport {
        bool deployed{}, tracking{};
      public:
        // British HELICOP slots. Zero here means silence (slot 0 is the pilot ID).
        constexpr unsigned Report(AirEvent event) {
            switch (event) {
            case AirEvent::Launch:
                if (deployed) return 0;
                deployed=true;
                return 32;
            case AirEvent::Contact:
                if (!deployed || tracking) return 0;
                tracking=true;
                return 76;
            case AirEvent::Breach:
                return tracking ? 82 : 0;
            case AirEvent::Lost:
                if (!tracking) return 0;
                tracking=false;
                return 64;
            case AirEvent::Return:
            case AirEvent::Reset:
                bool const returning=deployed && event==AirEvent::Return;
                tracking=deployed=false;
                return returning ? 40 : 0;
            }
            return 0;
        }
    };
}
