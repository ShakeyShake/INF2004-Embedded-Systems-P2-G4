/* esp-dl adapter for person_model.h.
 *
 * The only C++ in the XIAO firmware and the only file that touches the
 * esp-dl headers, which use float internally. It does not include
 * app.h (whose integer-only pragmas would reject those headers), and it
 * does no float arithmetic of its own: it copies integer boxes out of
 * the results and ignores result_t::score.
 */
#include "person_model.h"

#include <list>
#include "pedestrian_detect.hpp"

static PedestrianDetect *detector;

extern "C" bool person_model_init(void)
{
    if (detector == nullptr) {
        /* lazy_load = false: load now, so a missing model shows at boot */
        detector = new PedestrianDetect(PedestrianDetect::PICO_S8_V1, false);
    }
    return detector != nullptr;
}

extern "C" int person_model_detect(const uint16_t *rgb565, uint16_t width,
                                   uint16_t height, person_box_t *boxes,
                                   int max_boxes)
{
    if ((detector == nullptr) || (rgb565 == nullptr)) {
        return -1;
    }
    dl::image::img_t img;
    img.data = const_cast<uint16_t *>(rgb565);
    img.width = width;
    img.height = height;
    img.pix_type = dl::image::DL_IMAGE_PIX_TYPE_RGB565LE;

    /* Sorted by score, best first. */
    std::list<dl::detect::result_t> &results = detector->run(img);
    int count = 0;
    for (const dl::detect::result_t &r : results) {
        if ((boxes != nullptr) && (count < max_boxes) && (r.box.size() >= 4U)) {
            boxes[count].x0 = static_cast<int16_t>(r.box[0]);
            boxes[count].y0 = static_cast<int16_t>(r.box[1]);
            boxes[count].x1 = static_cast<int16_t>(r.box[2]);
            boxes[count].y1 = static_cast<int16_t>(r.box[3]);
        }
        ++count;
    }
    return count;
}
