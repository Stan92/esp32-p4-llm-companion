// ============================================================================
// Camera.cpp — Mise en route de la caméra et prise d'images en gris
// ============================================================================
// Le pilote esp_video reprend l'interface « V4L2 » de Linux. Vocabulaire :
//   ioctl(fd, COMMANDE, &structure) : envoie une commande au pilote. Renvoie 0 si tout va bien.
//   VIDIOC_S_FMT    : choisir le format des images
//   VIDIOC_REQBUFS  : annoncer combien de tampons on va prêter au pilote
//   VIDIOC_QBUF     : prêter un tampon au pilote (« queue »)
//   VIDIOC_DQBUF    : reprendre un tampon rempli (« dequeue ») ; attend qu'une image soit prête
//   VIDIOC_STREAMON / STREAMOFF : démarrer / arrêter le flux
// ============================================================================
#include "Camera.h"

#include <cstring>        // memset
#include <fcntl.h>        // open, O_RDONLY
#include <sys/ioctl.h>    // ioctl
#include <unistd.h>       // close

#include "bsp/esp-bsp.h"                     // bsp_i2c_get_handle
#include "esp_heap_caps.h"                   // heap_caps_aligned_calloc
#include "esp_log.h"
#include "esp_private/esp_cache_private.h"   // esp_cache_get_alignment
#include "esp_video_device.h"                // ESP_VIDEO_MIPI_CSI_DEVICE_NAME ("/dev/video0")
#include "esp_video_init.h"                  // esp_video_init
#include "linux/videodev2.h"                 // les structures et commandes V4L2

namespace companion::vision {

    namespace {

        const char* TAG = "vision.camera";

        // Les deux seuls types de tampons que nous utilisons, nommés une fois.
        constexpr int kCaptureType = V4L2_BUF_TYPE_VIDEO_CAPTURE;

        // Convertit un point « RGB565 » en gris.
        // RGB565 = 16 bits : 5 de rouge, 6 de vert, 5 de bleu. Le gris perçu par l'œil
        // est un mélange pondéré : le vert compte le plus, le bleu le moins.
        // Les poids (77, 150, 29) font 256 au total : « >> 8 » divise par 256.
        inline uint32_t Gray(uint16_t pixel)
        {
            const uint32_t red = (pixel >> 11) << 3;           // 5 bits ramenés sur 0..248
            const uint32_t green = ((pixel >> 5) & 0x3F) << 2; // 6 bits ramenés sur 0..252
            const uint32_t blue = (pixel & 0x1F) << 3;
            return (red * 77 + green * 150 + blue * 29) >> 8;
        }

    } // namespace

    bool Camera::Start()
    {
        if (running_)
        {
            return true;
        }

        // --- 1. Initialiser le pilote vidéo (une seule fois) ---
        if (!initialized_)
        {
            // Le capteur reçoit ses réglages par I2C (ici appelé « SCCB », le nom que les
            // fabricants de caméras donnent à leur variante). Ce bus est déjà ouvert par le
            // BSP pour le tactile : on passe sa poignée au lieu d'en ouvrir un second.
            const i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
            if (bus == nullptr)
            {
                ESP_LOGE(TAG, "Bus I2C absent : demarrer l'ecran avant la camera");
                return false;
            }

            // Structures C remplies champ par champ. « = {} » met tout à zéro d'abord.
            esp_video_init_csi_config_t csi = {};
            csi.sccb_config.init_sccb = false;        // false = le bus existe déjà
            csi.sccb_config.i2c_handle = bus;
            csi.sccb_config.freq = CONFIG_BSP_I2C_CLK_SPEED_HZ;
            csi.reset_pin = GPIO_NUM_NC;              // pas de broche de remise à zéro sur cette carte
            csi.pwdn_pin = GPIO_NUM_NC;               // ni de broche de mise en veille

            esp_video_init_config_t config = {};
            config.csi = &csi;

            const esp_err_t error = esp_video_init(&config);
            if (error != ESP_OK)
            {
                ESP_LOGE(TAG, "esp_video_init a echoue (%s) : camera absente ou mal branchee ?", esp_err_to_name(error));
                return false;
            }

            initialized_ = true;
        }

        // --- 2. Ouvrir le périphérique et régler le format ---
        if (!Open())
        {
            return false;
        }

        // --- 3. Prêter les tampons, puis démarrer le flux ---
        if (!QueueBuffers())
        {
            close(fd_);
            fd_ = -1;
            return false;
        }

        int type = kCaptureType;
        if (ioctl(fd_, VIDIOC_STREAMON, &type) != 0)
        {
            ESP_LOGE(TAG, "Demarrage du flux impossible");
            close(fd_);
            fd_ = -1;
            return false;
        }

        running_ = true;
        ESP_LOGI(TAG, "Camera en route : capteur %d x %d, images rendues %d x %d", width_, height_, Width(), Height());
        return true;
    }

    bool Camera::Open()
    {
        fd_ = open(ESP_VIDEO_MIPI_CSI_DEVICE_NAME, O_RDONLY);
        if (fd_ < 0)
        {
            ESP_LOGE(TAG, "Ouverture de %s impossible", ESP_VIDEO_MIPI_CSI_DEVICE_NAME);
            return false;
        }

        // Lire le format par défaut : il donne la taille d'image du capteur
        // (réglée dans sdkconfig.defaults : 800 x 800).
        v4l2_format format;
        std::memset(&format, 0, sizeof(format));
        format.type = kCaptureType;
        if (ioctl(fd_, VIDIOC_G_FMT, &format) != 0)
        {
            ESP_LOGE(TAG, "Lecture du format impossible");
            close(fd_);
            fd_ = -1;
            return false;
        }

        width_ = static_cast<int>(format.fmt.pix.width);
        height_ = static_cast<int>(format.fmt.pix.height);

        // Demander du RGB565 (2 octets par point). Le capteur produit une image « brute » ;
        // c'est le processeur d'image de l'ESP32-P4 (l'ISP) qui la convertit, sans coût pour nous.
        if (format.fmt.pix.pixelformat != V4L2_PIX_FMT_RGB565)
        {
            v4l2_format wanted;
            std::memset(&wanted, 0, sizeof(wanted));
            wanted.type = kCaptureType;
            wanted.fmt.pix.width = format.fmt.pix.width;
            wanted.fmt.pix.height = format.fmt.pix.height;
            wanted.fmt.pix.pixelformat = V4L2_PIX_FMT_RGB565;
            if (ioctl(fd_, VIDIOC_S_FMT, &wanted) != 0)
            {
                ESP_LOGE(TAG, "Format RGB565 refuse");
                close(fd_);
                fd_ = -1;
                return false;
            }
        }

        return true;
    }

    bool Camera::QueueBuffers()
    {
        // Annoncer nos tampons. « USERPTR » = c'est nous qui fournissons la mémoire.
        v4l2_requestbuffers request;
        std::memset(&request, 0, sizeof(request));
        request.count = kBufferCount;
        request.type = kCaptureType;
        request.memory = V4L2_MEMORY_USERPTR;
        if (ioctl(fd_, VIDIOC_REQBUFS, &request) != 0)
        {
            ESP_LOGE(TAG, "Demande de tampons refusee");
            return false;
        }

        for (int i = 0; i < kBufferCount; i++)
        {
            v4l2_buffer buffer;
            std::memset(&buffer, 0, sizeof(buffer));
            buffer.type = kCaptureType;
            buffer.memory = V4L2_MEMORY_USERPTR;
            buffer.index = i;
            // QUERYBUF nous apprend la taille qu'une image occupe (buffer.length).
            if (ioctl(fd_, VIDIOC_QUERYBUF, &buffer) != 0)
            {
                ESP_LOGE(TAG, "Interrogation du tampon %d impossible", i);
                return false;
            }

            // Première mise en route : allouer en PSRAM (800 x 800 x 2 = 1,3 Mo par tampon).
            // Le pilote écrit dans ces tampons par un mécanisme matériel (DMA) qui exige
            // une adresse alignée sur la taille d'une ligne de cache : d'où "aligned".
            if (buffers_[i] == nullptr)
            {
                size_t alignment = 0;
                esp_cache_get_alignment(MALLOC_CAP_SPIRAM, &alignment);
                bufferSize_ = buffer.length;
                buffers_[i] = static_cast<uint8_t*>(heap_caps_aligned_calloc(alignment, 1, bufferSize_, MALLOC_CAP_SPIRAM));
                if (buffers_[i] == nullptr)
                {
                    ESP_LOGE(TAG, "Plus de PSRAM pour un tampon de %u octets", static_cast<unsigned>(bufferSize_));
                    return false;
                }
            }

            buffer.m.userptr = reinterpret_cast<unsigned long>(buffers_[i]);
            buffer.length = bufferSize_;
            if (ioctl(fd_, VIDIOC_QBUF, &buffer) != 0)
            {
                ESP_LOGE(TAG, "Pret du tampon %d impossible", i);
                return false;
            }
        }

        return true;
    }

    void Camera::Stop()
    {
        if (!running_)
        {
            return;
        }

        int type = kCaptureType;
        ioctl(fd_, VIDIOC_STREAMOFF, &type);
        close(fd_);
        fd_ = -1;
        running_ = false;
        ESP_LOGI(TAG, "Camera arretee");
    }

    bool Camera::Grab(uint8_t* destination, size_t capacity)
    {
        const int outWidth = Width();
        const int outHeight = Height();
        if (!running_ || destination == nullptr || capacity < static_cast<size_t>(outWidth) * outHeight)
        {
            return false;
        }

        v4l2_buffer buffer;

        // Le capteur produit 50 images par seconde et nous en lisons quelques-unes :
        // le premier tampon disponible peut dater. On le rend aussitôt et on prend le suivant,
        // qui est forcément récent.
        for (int pass = 0; pass < 2; pass++)
        {
            std::memset(&buffer, 0, sizeof(buffer));
            buffer.type = kCaptureType;
            buffer.memory = V4L2_MEMORY_USERPTR;
            if (ioctl(fd_, VIDIOC_DQBUF, &buffer) != 0)
            {
                ESP_LOGW(TAG, "Aucune image disponible");
                return false;
            }

            if (pass == 0)
            {
                // Image écartée : on reprête le tampon tel quel.
                buffer.m.userptr = reinterpret_cast<unsigned long>(buffers_[buffer.index]);
                buffer.length = bufferSize_;
                if (ioctl(fd_, VIDIOC_QBUF, &buffer) != 0)
                {
                    return false;
                }
            }
        }

        // Conversion : chaque point de sortie est la MOYENNE d'un carré de 2 x 2 points
        // du capteur, passés en gris. Cela divise la taille par deux et lisse le bruit.
        const auto* source = reinterpret_cast<const uint16_t*>(buffers_[buffer.index]);
        for (int y = 0; y < outHeight; y++)
        {
            const uint16_t* top = source + static_cast<size_t>(2 * y) * width_;
            const uint16_t* bottom = top + width_;
            uint8_t* out = destination + static_cast<size_t>(y) * outWidth;
            for (int x = 0; x < outWidth; x++)
            {
                const uint32_t sum = Gray(top[2 * x]) + Gray(top[2 * x + 1]) + Gray(bottom[2 * x]) + Gray(bottom[2 * x + 1]);
                out[x] = static_cast<uint8_t>(sum >> 2);   // « >> 2 » = diviser par 4
            }
        }

        // Rendre le tampon au pilote pour une prochaine image.
        buffer.m.userptr = reinterpret_cast<unsigned long>(buffers_[buffer.index]);
        buffer.length = bufferSize_;
        return ioctl(fd_, VIDIOC_QBUF, &buffer) == 0;
    }

} // namespace companion::vision
