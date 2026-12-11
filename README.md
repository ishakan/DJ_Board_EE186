# DJ_Board_EE186

We built a custom embedded DJ board with dual-deck audio playback, real-time audio processing, physical mixing controls, and a robotic arm capable of manipulating the board!

<p align="center">
  <img src="dj-board.jpg" width="750">
</p>

## DJ Board Software

All of the software responsible for the functionality of the DJ board falls under the `dj-board-software` folder, which contains two main subfolders: `nucleo-board-code` and `daisy-seed-code`. These folders contain the firmware for the STM32 Nucleo microcontroller and Daisy Seed audio processing platform, respectively.

The STM32 Nucleo handles the physical user interface of the DJ board, using ADC to read analog inputs from potentiometers and sliders, GPIO to detect button presses, and I2C and DMA to interface with OLED displays. The STM32 communicates with the Daisy Seed via UART through a packet-based communication protocol, transmitting commands for song selection, playback, volume adjustment, crossfading, frequency equalization, and tempo synchronization.

The Daisy Seed handles SD card communication, WAV/FLAC audio decoding, independent dual-deck playback, and real-time digital signal processing. Digital filters separate each audio stream into low, mid, and high frequency bands, allowing users to independently adjust the gain of each band. Tempo synchronization is achieved by adjusting the playback rate of one song to match the BPM of the other. The two processed audio streams are then mixed and transmitted to the STM32 for DAC-based audio output.

## Robot Arm Software

The `robot-arm-software` folder contains the C firmware responsible for controlling the SO-101 robotic arm through a dedicated STM32 Nucleo microcontroller. The arm's six daisy-chained serial bus servos are connected to a Waveshare Bus Servo Adapter, which communicates with the STM32 via USART3 at 1 Mbps. Each servo has a unique ID and is individually controlled through a register-based serial communication protocol. DMA and interrupt callbacks are used to efficiently receive servo responses and transfer incoming data directly into memory. The code also implements a terminal-based control interface through LPUART1 and structured waypoint-based motion sequences, with functions for position feedback, torque control, travel limit validation, and coordinated joint movement. These sequences enable the robot to perform predefined DJ actions, including pressing playback and tempo synchronization buttons and manipulating volume sliders!

## Mechanical Design

The `CAD-files` folder contains the CAD models for the DJ board's mechanical housing and component layout. The mechanical housing was designed to securely integrate the electronic components, displays, and physical controls while remaining both human-friendly and robot-native. The placement, spacing, and geometry of the buttons, knobs, and sliders were designed with the robotic arm's range of motion and gripper accessibility in mind, enabling both human and robotic interaction with the same physical interface.

## Parts Used
- 2 × STM32 NUCLEO-L4R5ZI-P development boards
- 1 × Daisy Seed audio processing development board
- 1 × SO-101 robotic arm with six serial bus servos
- 1 × Waveshare Bus Servo Adapter
- OLED display
- Rotary encoder
- 6 × rotary potentiometers
- 3 x slide potentiometers
- 6 x push buttons
- MicroSD card and SD card reader
- Audio output components
- External robotic arm power supply
- Custom mechanical housing
- Miscellaneous
