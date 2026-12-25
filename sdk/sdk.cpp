#include "pch.h"

#include "sdk/sdk.h"

#include "core/log.h"
#include "sdk/globals.h"

#include <chrono>
#include <thread>

namespace sdk
{
    namespace
    {

        using namespace std::chrono_literals;

        constexpr std::int32_t primaryActorTickOffset = 0x28;
        constexpr auto readyTimeout = 120s;
        constexpr auto retryInterval = 250ms;

        std::string g_failure;

        bool fail(std::string_view reason)
        {
            if (g_failure != reason) LOG_INFO("SDK not ready: {}", reason);
            g_failure = reason;
            return false;
        }

        bool validateLayout()
        {
            try
            {
                const UObject* package = objectAt(0);
                if (!package) return fail("GObjects[0] is null");
                if (const std::string name = package->getName(); name != "CoreUObject")
                    return fail(std::format("GObjects[0] is named '{}' (name index {}), expected "
                                            "CoreUObject (FNamePool entry layout)",
                                            name,
                                            package->NamePrivate.ComparisonIndex));

                UObject* objectClass = objectAt(1);
                if (!objectClass || objectClass->getPath() != "CoreUObject.Object")
                    return fail("GObjects[1] is not CoreUObject.Object (UObject layout)");

                const UClass* actor = findClass("Engine.Actor");
                if (!actor) return fail("Engine.Actor not found");
                if (actor->SuperStruct != objectClass)
                    return fail("Actor super is not Object (UStruct::SuperStruct)");

                const FProperty* primaryActorTick = actor->findProperty("PrimaryActorTick");
                if (!primaryActorTick || primaryActorTick->Offset != primaryActorTickOffset)
                    return fail("Actor.PrimaryActorTick mismatch (UStruct::ChildProperties / "
                                "FProperty::Offset)");

                const UFunction* getLocation = actor->findFunction("K2_GetActorLocation");
                if (!getLocation)
                    return fail("Actor.K2_GetActorLocation not found (UStruct::Children)");
                if (!(getLocation->FunctionFlags & FUNC_Native))
                    return fail("K2_GetActorLocation is not native (UFunction::FunctionFlags)");

                return true;
            }
            catch (const std::exception& e)
            {
                return fail(e.what());
            }
        }

        bool locateAndValidate()
        {
            try
            {
                if (!globals::objectArray() && !globals::locateObjects())
                    return fail("GObjects not found");
                if (!globals::names() && !globals::locateNames())
                    return fail("FNamePool not found");
                if (!validateLayout()) return false;
                if (!globals::processEvent() && !globals::locateProcessEvent())
                    return fail("ProcessEvent not found in the UObject vtable");
                if (!globals::bindGeneratedSdk())
                    return fail("the generated SDK in cppsdk does not read GObjects");
                const SDK::UEngine* engine = SDK::UEngine::GetEngine();
                if (!engine) return fail("no Engine instance");
                LOG_INFO("Engine is {}", engine->GetFullName());
                LOG_INFO("SDK ready ({} objects)", objectCount());
                return true;
            }
            catch (const std::exception& e)
            {
                return fail(e.what());
            }
        }

        bool runGuarded(bool (*check)())
        {
            __try
            {
                return check();
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                return false;
            }
        }

    } // namespace

    bool initialize()
    {
        LOG_INFO("Image base 0x{:X}", imageBase());
        // The window opens before the engine has linked its classes and created its instance, so a
        // failed check only means a different game build once it has had time to pass.
        const auto deadline = std::chrono::steady_clock::now() + readyTimeout;
        while (!runGuarded(&locateAndValidate))
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                LOG_ERROR("SDK disabled, this game build does not match: {}", g_failure);
                return false;
            }
            std::this_thread::sleep_for(retryInterval);
        }
        return true;
    }

} // namespace sdk
