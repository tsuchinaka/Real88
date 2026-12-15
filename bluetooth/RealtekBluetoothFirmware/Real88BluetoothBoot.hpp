#ifndef Real88BluetoothBoot_hpp
#define Real88BluetoothBoot_hpp

#include <IOKit/IOService.h>
#include <IOKit/IOMessage.h>
#include <IOKit/acpi/IOACPIPlatformDevice.h>

class Real88BluetoothBoot : public IOService {
    OSDeclareDefaultStructors(Real88BluetoothBoot)
private:
    IONotifier *m_pmNotifier;
    static void resetThread(void *param, wait_result_t result);
    static IOACPIPlatformDevice *copySB();
    static bool evaluateBTRK(IOACPIPlatformDevice *sb, uint32_t value, IOReturn *out);
    static bool readGBTR(IOACPIPlatformDevice *sb, uint32_t *out);
    static IOReturn shutdownHandler(void *target, void *refCon, UInt32 messageType,
                                    IOService *provider, void *messageArgument, vm_size_t argSize);
    static bool isBTReady();
public:
    virtual bool start(IOService *provider) override;
    virtual void stop(IOService *provider) override;
};

#endif /* Real88BluetoothBoot_hpp */
