#ifndef Real88BluetoothBoot_hpp
#define Real88BluetoothBoot_hpp

#include <IOKit/IOService.h>
#include <IOKit/acpi/IOACPIPlatformDevice.h>

class Real88BluetoothBoot : public IOService {
    OSDeclareDefaultStructors(Real88BluetoothBoot)
private:
    static void resetThread(void *param, wait_result_t result);
    static IOACPIPlatformDevice *copySB();
    static bool evaluateBTRK(IOACPIPlatformDevice *sb, uint32_t value, IOReturn *out);
    static bool isBTReady();
public:
    virtual bool start(IOService *provider) override;
};

#endif /* Real88BluetoothBoot_hpp */
