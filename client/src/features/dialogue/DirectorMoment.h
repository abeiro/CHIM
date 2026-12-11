// Reports quiet moments to the server for the automatic director and plays the scene it offers.
// The server decides; this only asks while the world is quiet and turns an offered moment into one
// Director scene (DirectorSceneRequest::sendMoment). Nothing is spoken here.

#pragma once

namespace chim {
    class DirectorMoment {
    public:
        static constexpr auto REQUEST_PATH = "/api/v1/dialogue/director-moment";
        static constexpr auto REQUEST_TYPE = "dialogue.director.moment";

        // Game thread, from the player update after the narrator's idle roll. argIdle is the same quiet test
        // the narrator uses. Returns at once unless the server advertises director_moment, the world has been
        // quiet for a while and the last moment was long enough ago; an offered scene is started from here.
        static void poll(bool argIdle);
    };
}
