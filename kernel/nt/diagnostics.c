#include "diagnostics.h"

#include "nt.h"
#include "ntapi.h"
#include "../drivers/hda.h"
#include "../drivers/i2chid.h"
#include "../drivers/sof.h"
#include "../drivers/usb.h"
#include "../drivers/virtio_input.h"
#include "../hal/gpio.h"
#include "../ke/printf.h"
#include "../lib/string.h"
#include "../um/um_internal.h"

static NT_DRIVER_OBJECT g_driver;
static NtDriver g_transport = { .obj = &g_driver, .started = true };
static bool g_running;

/* Use the same drivers and report lines in the recovery Terminal and the
 * Win32 tools. The live microphone tests change shared DSP model state. */
int HardwareDiagnosticsRun(uint32_t operation, void (*say)(void *, const char *), void *context)
{
    if (__atomic_exchange_n(&g_running, true, __ATOMIC_ACQUIRE)) return -1;
    int failed;
    const char *name;
    char line[320];
    switch (operation) {
    case NOVA_HWDIAG_USB: {
        int usb = UsbHidSelfCheck(say, context);
        int virtio = VirtioInputSelfCheck(say, context);
        failed = usb < 0 || virtio < 0 ? 1 : usb + virtio;
        name = "usbcheck";
        break;
    }
    case NOVA_HWDIAG_HARDWARE: {
        int hda = HdaSelfCheck(say, context);
        int sof = SofSelfCheck(say, context);
        int i2c = I2cHidSelfCheck(say, context);
        failed = hda < 0 || sof < 0 || i2c < 0 ? 1 : hda + sof + i2c;
        name = "hwcheck";
        ksnprintf(line, sizeof(line), "     audio DSP on this machine: %s", SofStatus());
        say(context, line);
        ksnprintf(line, sizeof(line), "     GPIO controller on this machine: %s", GpioStatus());
        say(context, line);
        break;
    }
    case NOVA_HWDIAG_MICROPHONES:
        failed = SofModelMicrophones(say, context);
        name = "hwcheck mic";
        break;
    case NOVA_HWDIAG_MICROPHONES_SLEEP:
        failed = SofModelSleep(say, context);
        name = "hwcheck mic sleep";
        break;
    default:
        __atomic_store_n(&g_running, false, __ATOMIC_RELEASE);
        return -1;
    }
    ksnprintf(line, sizeof(line), "%s: %s, %d failed", name, failed ? "done" : "all passed", failed);
    say(context, line);
    __atomic_store_n(&g_running, false, __ATOMIC_RELEASE);
    return failed;
}

typedef struct {
    NovaHardwareDiagnosticResult *result;
    bool overflow;
} DiagnosticOutput;

static void append_line(void *context, const char *line)
{
    DiagnosticOutput *output = context;
    NovaHardwareDiagnosticResult *result = output->result;
    size_t length = strlen(line);
    if (output->overflow || length >= sizeof(result->lines) - result->bytes) {
        output->overflow = true;
        return;
    }
    memcpy(result->lines + result->bytes, line, length);
    result->bytes += length;
    result->lines[result->bytes++] = '\n';
}

static NT_STATUS run_diagnostic(NT_IRP *irp, const NT_IO_STACK_LOCATION *stack)
{
    if (!um_caller_is_admin()) return STATUS_ACCESS_DENIED;
    if (stack->Parameters.DeviceIoControl.IoControlCode != NOVA_HWDIAG_RUN)
        return STATUS_INVALID_DEVICE_REQUEST;
    void *buffer = irp->AssociatedIrp.SystemBuffer;
    if (!buffer || stack->Parameters.DeviceIoControl.InputBufferLength != sizeof(NovaHardwareDiagnosticRequest) ||
        stack->Parameters.DeviceIoControl.OutputBufferLength != sizeof(NovaHardwareDiagnosticResult))
        return STATUS_INVALID_PARAMETER;
    NovaHardwareDiagnosticRequest request = *(NovaHardwareDiagnosticRequest *)buffer;
    if (request.version != NOVA_HWDIAG_VERSION || request.operation < NOVA_HWDIAG_USB ||
        request.operation > NOVA_HWDIAG_MICROPHONES_SLEEP)
        return STATUS_INVALID_PARAMETER;

    DiagnosticOutput output = { .result = buffer };
    output.result->bytes = 0;
    int failed = HardwareDiagnosticsRun(request.operation, append_line, &output);
    if (failed < 0) return NT_STATUS_DEVICE_BUSY;
    if (output.overflow) return STATUS_BUFFER_TOO_SMALL;
    output.result->failed = failed;
    irp->IoStatus.Information = offsetof(NovaHardwareDiagnosticResult, lines) + output.result->bytes;
    return STATUS_SUCCESS;
}

static NT_API NT_STATUS diagnostic_dispatch(NT_DEVICE_OBJECT *device, NT_IRP *irp)
{
    (void)device;
    const NT_IO_STACK_LOCATION *stack = NtIrpCurrentStack(irp);
    NT_STATUS status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    switch (stack->MajorFunction) {
    case NT_IRP_MJ_CREATE:
        if (!um_caller_is_admin()) status = STATUS_ACCESS_DENIED;
        else status = stack->FileObject->FileName.Length ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
        break;
    case NT_IRP_MJ_CLEANUP:
    case NT_IRP_MJ_CLOSE:
        status = STATUS_SUCCESS;
        break;
    case NT_IRP_MJ_DEVICE_CONTROL:
        status = run_diagnostic(irp, stack);
        break;
    }
    irp->IoStatus.Status = status;
    nt_IofCompleteRequest(irp, 0);
    return status;
}

void HardwareDiagnosticsInit(void)
{
    static NT_WCHAR nt_path[] = u"\\Device\\NovaHardwareDiagnostics";
    static NT_WCHAR dos_path[] = u"\\DosDevices\\NovaHardwareDiagnostics";
    NT_UNICODE_STRING name = { sizeof(nt_path) - sizeof(NT_WCHAR), sizeof(nt_path), nt_path };
    NT_UNICODE_STRING link = { sizeof(dos_path) - sizeof(NT_WCHAR), sizeof(dos_path), dos_path };
    NT_DEVICE_OBJECT *device;
    g_driver.Type = 4;
    g_driver.Size = sizeof(g_driver);
    if (!NT_SUCCESS(nt_IoCreateDevice(&g_driver, 0, &name, NT_FILE_DEVICE_UNKNOWN, 0, false, &device))) {
        kprintf("[HWDIAG] Could not register the hardware diagnostics device\n");
        return;
    }
    if (!NT_SUCCESS(nt_IoCreateSymbolicLink(&link, &name))) {
        nt_IoDeleteDevice(device);
        kprintf("[HWDIAG] Could not publish the hardware diagnostics device name\n");
        return;
    }
    NtIoAddDriver(&g_transport);
    g_driver.MajorFunction[NT_IRP_MJ_CREATE] = diagnostic_dispatch;
    g_driver.MajorFunction[NT_IRP_MJ_CLEANUP] = diagnostic_dispatch;
    g_driver.MajorFunction[NT_IRP_MJ_CLOSE] = diagnostic_dispatch;
    g_driver.MajorFunction[NT_IRP_MJ_DEVICE_CONTROL] = diagnostic_dispatch;
    device->Flags &= ~NT_DO_DEVICE_INITIALIZING;
}
