#include <app/SafeAttributePersistenceProvider.h>

namespace chip {
namespace app {

namespace {

SafeAttributePersistenceProvider * gSafeAttributeSaver = nullptr;

} // anonymous namespace

SafeAttributePersistenceProvider * GetSafeAttributePersistenceProvider()
{
    return gSafeAttributeSaver;
}

void SetSafeAttributePersistenceProvider(SafeAttributePersistenceProvider * aProvider)
{
    VerifyOrReturn(aProvider != nullptr);
    gSafeAttributeSaver = aProvider;
}

} // namespace app
} // namespace chip

#if CHIP_CONFIG_TEST
namespace chip::Testing {

ScopedSafeAttributePersistenceProvider::ScopedSafeAttributePersistenceProvider(app::SafeAttributePersistenceProvider * provider) :
    mPreviousProvider(app::gSafeAttributeSaver)
{
    app::gSafeAttributeSaver = provider;
}

ScopedSafeAttributePersistenceProvider::~ScopedSafeAttributePersistenceProvider()
{
    app::gSafeAttributeSaver = mPreviousProvider;
}

} // namespace chip::Testing
#endif // CHIP_CONFIG_TEST
