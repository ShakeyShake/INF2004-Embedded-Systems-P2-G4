# Plan A expression photo capture

`capture_photos.ipynb` collects training photos (happy, upset, neutral)
from the XIAO camera through its existing `/capture` page, with a live
preview and a "10/60 happy" counter. Helpers are in `expression_tools.py`.
Laptop only: nothing here runs on the Pico or the XIAO.

1. Give the XIAO Wi-Fi (`xiao/src/secrets.h`), flash it, note its IP.
2. `pip install opencv-python numpy ipywidgets`, then open the notebook in
   VS Code or Jupyter.
3. Set the IP and a session name, run the cells and use the buttons.
   Each run saves into a new folder
   `../lockina_expression_data/raw/<session>_<date-time>/`.
4. After all sessions, run the last cell to crop faces to 96x96 grayscale.

Target: about 300 photos per expression (5 sessions x 60), at least 150.
Photos stay outside the repo and are deleted after the Plan A evaluation
(Week 6 NFR12).
