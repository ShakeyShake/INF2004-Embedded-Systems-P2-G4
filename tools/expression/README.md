# Plan A expression model

Everything runs on the laptop: no robot, no XIAO needed.

- `expression_model.ipynb` - capture, prepare, train, int8 quantise, export
- `capture_app.html` - capture page the notebook serves on `http://localhost:8765/`

1. Python 3.10-3.12, then `pip install opencv-python numpy matplotlib tensorflow`
2. Open the notebook from this folder and run section 1 and 2. The capture
   page opens in the browser: pick an expression, take photos, watch the
   counters. New session name whenever lighting or place changes.
3. Run sections 3-6 to crop, train, quantise and export.

Photos live in `../lockina_expression_data/` next to the repo, never inside it.
Clear notebook outputs before committing - the sample grid embeds face crops.
Delete the photos after the Plan A evaluation (Week 6 NFR12).
