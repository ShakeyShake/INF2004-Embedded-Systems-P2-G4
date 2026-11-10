# Plan A expression data capture

`capture_faces.py` collects training photos from the XIAO camera through
its existing `/capture` page, then crops the face to 96x96 grayscale.

1. Give the XIAO Wi-Fi (`xiao/src/secrets.h`), flash it and note the IP it
   prints. Open `http://<ip>/` once to check the picture.
2. `pip install opencv-python numpy`
3. One run per session (different lighting, place or time of day):
   `python tools/expression/capture_faces.py capture --xiao <ip> --session desk_day`
   SPACE starts a burst of 60 photos per class; move your head a little
   during each burst. Frames without a face are not saved.
4. After all sessions: `python tools/expression/capture_faces.py prepare`

Target: about 300 photos per class (5 sessions x 60), at least 150.
Photos are stored in `../lockina_expression_data`, outside the repo, and
are deleted after the Plan A evaluation (Week 6 NFR12).
