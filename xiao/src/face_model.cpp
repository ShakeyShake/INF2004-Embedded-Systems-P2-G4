/* esp-dl adapter for face_model.h. like person_model.cpp, the only place
 * that sees esp-dl's float-using headers - no app.h, no float maths here
 */
#include "face_model.h"

#include <list>
#include "human_face_detect.hpp"

static HumanFaceDetect *detector;

extern "C" bool face_model_init(void)
{
    if (detector == nullptr) {
        /* lazy_load off - a missing model shows at boot, not mid-session */
        detector = new HumanFaceDetect(HumanFaceDetect::MSRMNP_S8_V1, false);
        /* default 0.5 found a face in 12 of 303 frames on the robot (from
         * below, dim, glasses - xiao_neutral.log). 0.3 on both stages.
         * constants handed to the library, no float maths here
         */
        detector->set_score_thr(0.3F, 0);
        detector->set_score_thr(0.3F, 1);
    }
    return detector != nullptr;
}

extern "C" int face_model_detect(const uint16_t *rgb565, uint16_t width,
                                 uint16_t height, face_box_t *biggest)
{
    if ((detector == nullptr) || (rgb565 == nullptr)) {
        return -1;
    }
    dl::image::img_t img;
    img.data = const_cast<uint16_t *>(rgb565);
    img.width = width;
    img.height = height;
    img.pix_type = dl::image::DL_IMAGE_PIX_TYPE_RGB565LE;

    std::list<dl::detect::result_t> &results = detector->run(img);
    int count = 0;
    int32_t best_area = -1;
    for (const dl::detect::result_t &r : results) {
        if (r.box.size() < 4U) {
            continue;
        }
        ++count;
        int32_t area = (r.box[2] - r.box[0]) * (r.box[3] - r.box[1]);
        /* several faces - biggest wins, same rule as the training crops */
        if ((biggest != nullptr) && (area > best_area)) {
            best_area = area;
            biggest->x0 = static_cast<int16_t>(r.box[0]);
            biggest->y0 = static_cast<int16_t>(r.box[1]);
            biggest->x1 = static_cast<int16_t>(r.box[2]);
            biggest->y1 = static_cast<int16_t>(r.box[3]);
        }
    }
    return count;
}
