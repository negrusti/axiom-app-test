package com.axiom.headingdisplay;

import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.widget.TextView;

import androidx.appcompat.app.AppCompatActivity;

import java.util.Locale;

public class MainActivity extends AppCompatActivity {
    private static final String DEGREE_SUFFIX = "\u00B0";
    private static final String CAN_INTERFACE = "can0";
    private static final long UI_REFRESH_MS = 100L;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable refreshTask = new Runnable() {
        @Override
        public void run() {
            renderState();
            handler.postDelayed(this, UI_REFRESH_MS);
        }
    };

    private TextView headingValue;
    private TextView statusText;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);
        headingValue = findViewById(R.id.headingValue);
        statusText = findViewById(R.id.statusText);
        enterImmersiveMode();
    }

    @Override
    protected void onStart() {
        super.onStart();
        HeadingNative.startReader(CAN_INTERFACE);
        handler.post(refreshTask);
    }

    @Override
    protected void onStop() {
        handler.removeCallbacks(refreshTask);
        HeadingNative.stopReader();
        super.onStop();
    }

    private void renderState() {
        if (HeadingNative.hasHeading()) {
            float heading = normalizeHeading(HeadingNative.getLatestHeading());
            headingValue.setText(String.format(Locale.US, "%05.1f%s", heading, DEGREE_SUFFIX));
        } else {
            headingValue.setText("---.-" + DEGREE_SUFFIX);
        }
        statusText.setText(HeadingNative.getStatusMessage());
    }

    private float normalizeHeading(float heading) {
        float normalized = heading % 360.0f;
        if (normalized < 0.0f) {
            normalized += 360.0f;
        }
        return normalized;
    }

    private void enterImmersiveMode() {
        View decorView = getWindow().getDecorView();
        decorView.setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
        );
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            enterImmersiveMode();
        }
    }
}
