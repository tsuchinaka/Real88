#ifndef RealtekBluetoothFirmware_hpp
#define RealtekBluetoothFirmware_hpp

#include <IOKit/IOLocks.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IONotifier.h>
#include <IOKit/IOService.h>
#include <IOKit/usb/IOUSBHostDevice.h>
#include "BtRtl.h"

class RealtekBluetoothFirmware : public IOService {
    OSDeclareDefaultStructors(RealtekBluetoothFirmware)

private:
    BtRtl *m_pController {nullptr};
    IOUSBHostDevice *m_pUSBDevice {nullptr};
    IONotifier *m_pPmNotifier {nullptr};
    IOLock *m_pStateLock {nullptr};
    bool m_bDroppedOnShutdown {false};

    static IOReturn pmInterestHandler(void *target, void *refCon, UInt32 messageType,
                                      IOService *provider, void *messageArgument, vm_size_t argSize);
    static bool isFirmwareLoadedOnDevice(IOService *dev);

public:
    virtual IOService *probe(IOService *provider, SInt32 *score) override;
    virtual bool start(IOService *provider) override;
    virtual void stop(IOService *provider) override;
    virtual void free() override;
};

#endif /* RealtekBluetoothFirmware_hpp */
