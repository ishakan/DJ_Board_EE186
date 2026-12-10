#include "daisy_seed.h"

using namespace daisy;

DaisySeed board;

int main()
{
    board.Init();
#ifdef EE186_GPIO_TEST
    // Seed2 DFM bank C position 7, D15/A0, STM32 PC0.
    GPIO signal;
    signal.Init(Pin(PORTC, 0), GPIO::Mode::OUTPUT);
#endif

    bool high = false;
    while(true)
    {
#ifdef EE186_GPIO_TEST
        signal.Write(high);
#endif
        board.SetLed(high);
        System::Delay(1000);
        high = !high;
    }
}
