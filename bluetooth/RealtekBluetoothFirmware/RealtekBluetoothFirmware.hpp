#ifndef RealtekBluetoothFirmware_hpp
#define RealtekBluetoothFirmware_hpp

#include <IOKit/IOLocks.h>
#include <IOKit/IOService.h>
#include <IOKit/usb/IOUSBHostDevice.h>
#include "BtRtl.h"

class RealtekBluetoothFirmware : public IOService {
    OSDeclareDefaultStructors(RealtekBluetoothFirmware)

private:
    BtRtl *m_pController {nullptr};
    IOUSBHostDevice *m_pUSBDevice {nullptr};
    IOLock *m_pStateLock {nullptr};

    static bool isFirmwareLoadedOnDevice(IOService *dev);

public:
    virtual IOService *probe(IOService *provider, SInt32 *score) override;
    virtual bool start(IOService *provider) override;
    virtual void stop(IOService *provider) override;
    virtual void free() override;
};

#endif /* RealtekBluetoothFirmware_hpp */
