  INF MdeModulePkg/Core/Dxe/DxeMain.inf
  INF MdeModulePkg/Universal/PCD/Dxe/Pcd.inf
  INF ArmPkg/Drivers/CpuDxe/CpuDxe.inf
  INF MdeModulePkg/Core/RuntimeDxe/RuntimeDxe.inf
  INF MdeModulePkg/Universal/SecurityStubDxe/SecurityStubDxe.inf
  INF MdeModulePkg/Universal/WatchdogTimerDxe/WatchdogTimer.inf
  INF MdeModulePkg/Universal/CapsuleRuntimeDxe/CapsuleRuntimeDxe.inf
  INF MdeModulePkg/Universal/ReportStatusCodeRouter/RuntimeDxe/ReportStatusCodeRouterRuntimeDxe.inf
  INF MdeModulePkg/Universal/StatusCodeHandler/RuntimeDxe/StatusCodeHandlerRuntimeDxe.inf
  INF MdeModulePkg/Universal/Variable/RuntimeDxe/VariableRuntimeDxe.inf
  INF EmbeddedPkg/EmbeddedMonotonicCounter/EmbeddedMonotonicCounter.inf
  INF EmbeddedPkg/SimpleTextInOutSerial/SimpleTextInOutSerial.inf
  INF MdeModulePkg/Universal/ResetSystemRuntimeDxe/ResetSystemRuntimeDxe.inf
  INF EmbeddedPkg/RealTimeClockRuntimeDxe/RealTimeClockRuntimeDxe.inf
  INF EmbeddedPkg/MetronomeDxe/MetronomeDxe.inf
  INF MdeModulePkg/Universal/PrintDxe/PrintDxe.inf
  INF MdeModulePkg/Universal/DevicePathDxe/DevicePathDxe.inf
  INF MdeModulePkg/Universal/Console/ConPlatformDxe/ConPlatformDxe.inf
  INF MdeModulePkg/Universal/Console/ConSplitterDxe/ConSplitterDxe.inf
  INF MdeModulePkg/Universal/Console/GraphicsConsoleDxe/GraphicsConsoleDxe.inf
  INF MdeModulePkg/Universal/HiiDatabaseDxe/HiiDatabaseDxe.inf
  INF ArmPkg/Drivers/ArmGicDxe/ArmGicDxe.inf
  INF ArmPkg/Drivers/TimerDxe/TimerDxe.inf


!if $(USE_CUSTOM_DISPLAY_DRIVER) == 0
  INF SiliciumPkg/Drivers/SimpleFbDxe/SimpleFbDxe.inf
!endif


  INF akitawoa64Pkg/Drivers/Woa64UfsDxe/Woa64UfsDxe.inf
  INF MdeModulePkg/Bus/Scsi/ScsiBusDxe/ScsiBusDxe.inf
  INF MdeModulePkg/Bus/Scsi/ScsiDiskDxe/ScsiDiskDxe.inf
  INF MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf
  INF MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf
  INF MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf
  INF FatPkg/EnhancedFatDxe/Fat.inf
  INF akitaPkg/Drivers/AkitaSlotDxe/AkitaSlotDxe.inf
  INF akitawoa64Pkg/Drivers/Woa64ConsoleDxe/Woa64ConsoleDxe.inf
  INF akitawoa64Pkg/Drivers/Woa64WatchdogDxe/Woa64WatchdogDxe.inf
  INF akitawoa64Pkg/Drivers/Woa64RngDxe/Woa64RngDxe.inf
  INF akitawoa64Pkg/Drivers/Woa64ChosenDxe/Woa64ChosenDxe.inf
!if $(WOA64_USB_LOG) == TRUE
  INF akitawoa64Pkg/Drivers/Woa64UsbSerialDxe/Woa64UsbSerialDxe.inf
!endif
!if $(WOA64_POSTMORTEM) == TRUE
  INF akitawoa64Pkg/Drivers/Woa64PostMortemDxe/Woa64PostMortemDxe.inf
!endif
!if $(WOA64_RESET_TO_FASTBOOT) == TRUE
  INF akitawoa64Pkg/Drivers/Woa64RebootModeDxe/Woa64RebootModeDxe.inf
!endif
!if $(WOA64_EL2MON) == TRUE
  INF akitawoa64Pkg/Drivers/Woa64El2MonitorDxe/Woa64El2MonitorDxe.inf
!endif
  INF MdeModulePkg/Universal/SerialDxe/SerialDxe.inf
  INF MdeModulePkg/Universal/BdsDxe/BdsDxe.inf
