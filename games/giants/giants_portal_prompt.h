#pragma once

#include "host/portal_prompt.h"
#include <cstdint>
#include <string_view>

// Giants' "place a Skylander on the portal" prompt. Giants has no prompt object: its portal screens are run by a game
// script, the "Portal Control" state machine, and two of the script's variables say what is on screen (public facts:
// tsapZ/GiantsRecomp docs/runtime/host/portal.md and src/game/portal_prompt_watch.cpp, MIT; every vtable and offset below was
// checked against the running title, docs/runtime/host/portal.md):
// - script variables are ScriptReference objects (vtable 0x820DF750): +8 a pointer to the variable's name, +0x1C its value;
// - "portal error string": 0 while no portal screen is up, else a StringInfo (vtable 0x820DD548) whose +8 points to its
//   text key, "203_PortalError_TagTypeNotOnPortal" = "Please put a Skylander on the Portal of Power.";
// - "current state name": a state object (vtable 0x820DFE40) whose +8 points to its name: "Portal Control - Portal - 0 -
//   Idle P1 Only" at player 1's prompt, "... Idle P2 Only" at player 2's, "Portal Control - In Game - 0 - Idle" in play.
namespace portalprompt
{
    constexpr uint32_t GiantsScriptReferenceVtable = 0x820DF750, GiantsStringInfoVtable = 0x820DD548,
                       GiantsStateVtable = 0x820DFE40;
    constexpr uint32_t GiantsNameOffset = 8, GiantsValueOffset = 0x1C;
    constexpr std::string_view GiantsErrorVariable = "portal error string", GiantsStateVariable = "current state name";
    constexpr std::string_view GiantsPortalStatePrefix = "Portal Control - ";

    // Which pad plays which player: the script list "player data" (+0x18 its storage: +8 the count, +0x14 the items,
    // +0x18 their type) holds the players' "Player Joined Data" in order. A record's storage (+0x18) has its members at
    // +0x14; the 61st, "controller", is a ScriptReference to "physical controller 1" to "4", the pads' users.
    constexpr uint32_t GiantsScriptListVtable = 0x820DF2A8, GiantsListStorageVtable = 0x820DF480,
                       GiantsStructureVtable = 0x820E1038, GiantsStructureStorageVtable = 0x820DD630,
                       GiantsTypeVtable = 0x820E0F50, GiantsControllerVtable = 0x820E1640;
    constexpr uint32_t GiantsStorageOffset = 0x18, GiantsCountOffset = 8, GiantsItemsOffset = 0x14,
                       GiantsItemTypeOffset = 0x18, GiantsControllerMember = 60;
    constexpr std::string_view GiantsPlayersList = "player data", GiantsPlayerType = "Player Joined Data",
                               GiantsControllerVariable = "controller", GiantsLoadedVariable = "loaded data",
                               GiantsControllerPrefix = "physical controller ";

    // Whose figure is whose: the record's 23rd member, "loaded data", is a ScriptReference to the player's "Portal
    // Loaded Data", 0 without a figure. Its 26th member, "tag", is a structure; its 2nd, "rfid", is an integer (its value
    // at +0x20): the first four bytes of the figure, its identity.
    constexpr uint32_t GiantsLoadedMember = 22, GiantsTagMember = 25, GiantsRfidMember = 1, GiantsIntegerOffset = 0x20;

    // The prompt for what the title shows: the key of the portal message on screen ("" for none) and the state's name.
    // A figure is asked for (203 TagTypeNotOnPortal, 301 ToyMissing, 304 NeedsRemoval_Minion) by player 1, or by
    // player 2 in the states named "... P2 ..."; the other portal messages (too many toys, locations, data) are not requests.
    Prompt ClassifyGiants(std::string_view errorKey, std::string_view stateName);
    // True while the game brings a figure in: the states "Portal Control - Magic Moment - 1" to "- 4 - Show Minion"; a
    // swap made then is often dropped (docs/runtime/host/toybox_ux.md, "A quick swap the game missed"). Not "Z - Canceled".
    bool GiantsArriving(std::string_view stateName);
    // The user (0 to 3) of a controller's name, -1 for any other name.
    int GiantsControllerUser(std::string_view name);
    // The player (0 to 3) a user plays, from the users of Players 1 and 2 (-1: not in yet). A pad that plays nobody
    // gets the place left free.
    int GiantsPlayerOfUser(int user, int player1User, int player2User);
    // The player (0 or 1) whose figure has this identity, from those of Players 1 and 2 (0: no figure), -1: nobody yet.
    int GiantsPlayerOfFigure(uint32_t identity, uint32_t player1Figure, uint32_t player2Figure);
}
