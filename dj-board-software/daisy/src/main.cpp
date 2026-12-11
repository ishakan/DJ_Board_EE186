#include "daisy_seed.h"

using namespace daisy;

DaisySeed board;

// Blink the onboard LED. The GPIO test also toggles a pin.
int main()
{
    // Set up the Daisy hardware before using the LED or pins.
    board.Init();

#ifdef EE186_GPIO_TEST
    // Configure connector pin C7 (Daisy D15/A0, STM32 PC0) as an output.
    GPIO signal;
    signal.Init(Pin(PORTC, 0), GPIO::Mode::OUTPUT);
#endif

    // Start with the LED off and switch states once per second.
    bool high = false;
    while(true)
    {
#ifdef EE186_GPIO_TEST
        // Give the test pin the same on/off signal as the LED.
        signal.Write(high);
#endif
        board.SetLed(high);
        System::Delay(1000);
        high = !high;
    }
}
