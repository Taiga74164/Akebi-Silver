#pragma once

namespace cheat::features
{

    // One-shot debug actions on the cached battle monsters and the team.
    class BattleActions final : public core::Feature
    {
        public:
        BattleActions();

        void drawMenu() override;

        private:
        static void killAll();
        static void stunAll();
        static void addRevive();

        core::HotkeyField m_killKey{configPath("kill_key"), {}, &BattleActions::killAll};
        core::HotkeyField m_stunKey{configPath("stun_key"), {}, &BattleActions::stunAll};
        core::HotkeyField m_reviveKey{configPath("revive_key"), {}, &BattleActions::addRevive};
    };

} // namespace cheat::features
