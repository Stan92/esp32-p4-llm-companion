// ============================================================================
// MotionSensor.cpp — Le détecteur de mouvement infrarouge (type AM312)
// ============================================================================
#include "MotionSensor.h"

#include "driver/gpio.h"   // gpio_config, gpio_get_level, les interruptions de broche
#include "esp_attr.h"      // IRAM_ATTR
#include "esp_err.h"

namespace companion::sensors {

    // IRAM_ATTR : place la fonction en mémoire vive. Une interruption peut arriver
    // pendant une écriture en flash, moment où le code rangé en flash est illisible.
    void IRAM_ATTR MotionSensor::OnRisingEdge(void* self)
    {
        static_cast<MotionSensor*>(self)->seen_.store(true, std::memory_order_relaxed);
    }

    bool MotionSensor::Init(int gpio)
    {
        gpio_ = gpio;
        const gpio_num_t pin = static_cast<gpio_num_t>(gpio);

        gpio_config_t config = {};
        config.pin_bit_mask = 1ULL << gpio;
        config.mode = GPIO_MODE_INPUT;
        config.pull_up_en = GPIO_PULLUP_DISABLE;
        config.pull_down_en = GPIO_PULLDOWN_ENABLE;   // broche libre = état bas
        config.intr_type = GPIO_INTR_POSEDGE;         // prévenir à chaque montée du signal
        if (gpio_config(&config) != ESP_OK)
        {
            gpio_ = -1;
            return false;
        }

        // Le service qui distribue les interruptions aux broches est commun à tout le
        // firmware : un autre composant (le tactile) peut l'avoir déjà installé, ce que
        // signale ESP_ERR_INVALID_STATE. Ce n'est pas une erreur pour nous.
        const esp_err_t service = gpio_install_isr_service(0);
        if (service != ESP_OK && service != ESP_ERR_INVALID_STATE)
        {
            gpio_ = -1;
            return false;
        }

        if (gpio_isr_handler_add(pin, &MotionSensor::OnRisingEdge, this) != ESP_OK)
        {
            gpio_ = -1;
            return false;
        }
        return true;
    }

    bool MotionSensor::Poll()
    {
        // exchange : lit le drapeau et le remet à false en une seule opération, pour
        // qu'une interruption arrivée entre les deux ne soit pas perdue.
        return seen_.exchange(false, std::memory_order_relaxed);
    }

    bool MotionSensor::Level() const
    {
        return gpio_ >= 0 && gpio_get_level(static_cast<gpio_num_t>(gpio_)) != 0;
    }

} // namespace companion::sensors
