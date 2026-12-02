package com.matter.casting;

import android.content.Intent;
import android.os.Bundle;
import android.util.Log;
import androidx.appcompat.app.AppCompatActivity;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentTransaction;
import com.chip.casting.AppParameters;
import com.chip.casting.DiscoveredNodeData;
import com.chip.casting.R;
import com.chip.casting.TvCastingApp;
import com.chip.casting.app.CertTestFragment;
import com.chip.casting.app.CommissionerDiscoveryFragment;
import com.chip.casting.app.ConnectionFragment;
import com.chip.casting.app.ContentLauncherFragment;
import com.chip.casting.app.MediaPlaybackFragment;
import com.chip.casting.app.SelectClusterFragment;
import com.chip.casting.util.GlobalCastingConstants;
import com.matter.casting.core.CastingApp;
import com.matter.casting.core.CastingPlayer;
import com.matter.casting.support.MatterError;
import java.util.Random;

public class MainActivity extends AppCompatActivity
    implements CommissionerDiscoveryFragment.Callback,
        ConnectionFragment.Callback,
        SelectClusterFragment.Callback,
        DiscoveryExampleFragment.Callback,
        ConnectionExampleFragment.Callback,
        ActionSelectorFragment.Callback {

  private static final String TAG = MainActivity.class.getSimpleName();
  // Optional launch extras that let tests on slow emulators lengthen DNS-SD timeouts.
  private static final String EXTRA_BROWSE_SERVICE_TIMEOUT_MS = "browseServiceTimeoutMs";
  private static final String EXTRA_RESOLVE_SERVICE_TIMEOUT_MS = "resolveServiceTimeoutMs";
  private static boolean sLegacyJniInitialized = false;

  private TvCastingApp tvCastingApp;

  @Override
  protected void onCreate(Bundle savedInstanceState) {
    super.onCreate(savedInstanceState);
    setContentView(R.layout.activity_main);

    Log.i(TAG, "ChipCastingSimplified = " + GlobalCastingConstants.ChipCastingSimplified);
    long browseServiceTimeoutMs =
        getIntent()
            .getLongExtra(
                EXTRA_BROWSE_SERVICE_TIMEOUT_MS,
                com.matter.casting.support.AppParameters.DEFAULT_BROWSE_SERVICE_TIMEOUT_MS);
    if (browseServiceTimeoutMs <= 0) {
      browseServiceTimeoutMs =
          com.matter.casting.support.AppParameters.DEFAULT_BROWSE_SERVICE_TIMEOUT_MS;
    }
    long resolveServiceTimeoutMs =
        getIntent()
            .getLongExtra(
                EXTRA_RESOLVE_SERVICE_TIMEOUT_MS,
                com.matter.casting.support.AppParameters.DEFAULT_RESOLVE_SERVICE_TIMEOUT_MS);
    if (resolveServiceTimeoutMs <= 0) {
      resolveServiceTimeoutMs =
          com.matter.casting.support.AppParameters.DEFAULT_RESOLVE_SERVICE_TIMEOUT_MS;
    }
    boolean ret;
    if (GlobalCastingConstants.ChipCastingSimplified) {
      CastingApp castingApp = CastingApp.getInstance();
      if (castingApp.isRunning()) {
        Log.i(TAG, "Matter TV casting library already running");
        ret = true;
      } else if (castingApp.isInitialized()) {
        MatterError startErr = castingApp.start();
        if (startErr.hasNoError()) {
          Log.i(TAG, "Started already-initialized Matter TV casting library");
          ret = true;
        } else {
          Log.e(TAG, "Failed to start Matter TV casting library: " + startErr);
          ret = false;
        }
      } else {
        MatterError initErr =
            InitializationExample.initAndStart(
                this.getApplicationContext(), browseServiceTimeoutMs, resolveServiceTimeoutMs);
        if (initErr.hasError()) {
          Log.e(TAG, "Failed to initialize Matter TV casting library: " + initErr);
        }
        ret = initErr.hasNoError();
      }
    } else {
      ret = initJni();
      if (!ret) {
        Log.e(TAG, "Failed to initialize Matter TV casting library");
      }
    }
    if (!ret) {
      return;
    }

    if (savedInstanceState == null
        || getSupportFragmentManager().findFragmentById(R.id.main_fragment_container) == null) {
      Fragment fragment =
          GlobalCastingConstants.ChipCastingSimplified
              ? DiscoveryExampleFragment.newInstance()
              : CommissionerDiscoveryFragment.newInstance(tvCastingApp);
      getSupportFragmentManager()
          .beginTransaction()
          .replace(R.id.main_fragment_container, fragment, fragment.getClass().getSimpleName())
          .commit();
    }
  }

  @Override
  protected void onNewIntent(Intent intent) {
    super.onNewIntent(intent);
    setIntent(intent);
  }

  @Override
  public void handleCommissioningButtonClicked(DiscoveredNodeData commissioner) {
    showFragment(ConnectionFragment.newInstance(tvCastingApp, commissioner));
  }

  @Override
  public void handleConnectionButtonClicked(
      CastingPlayer castingPlayer, boolean useCommissionerGeneratedPasscode) {
    Log.i(TAG, "MainActivity.handleConnectionButtonClicked()");
    showFragment(
        ConnectionExampleFragment.newInstance(castingPlayer, useCommissionerGeneratedPasscode));
  }

  @Override
  public void handleCommissioningComplete() {
    showFragment(SelectClusterFragment.newInstance(tvCastingApp));
  }

  @Override
  public void handleConnectionComplete(
      CastingPlayer castingPlayer, boolean useCommissionerGeneratedPasscode) {
    Log.i(TAG, "MainActivity.handleConnectionComplete()");
    showFragment(
        ActionSelectorFragment.newInstance(castingPlayer, useCommissionerGeneratedPasscode));
  }

  @Override
  public void handleContentLauncherLaunchURLSelected(
      CastingPlayer selectedCastingPlayer, boolean useCommissionerGeneratedPasscode) {
    showFragment(
        ContentLauncherLaunchURLExampleFragment.newInstance(
            selectedCastingPlayer, useCommissionerGeneratedPasscode));
  }

  @Override
  public void handleApplicationBasicReadVendorIDSelected(
      CastingPlayer selectedCastingPlayer, boolean useCommissionerGeneratedPasscode) {
    showFragment(
        ApplicationBasicReadVendorIDExampleFragment.newInstance(
            selectedCastingPlayer, useCommissionerGeneratedPasscode));
  }

  @Override
  public void handleMediaPlaybackSubscribeToCurrentStateSelected(
      CastingPlayer selectedCastingPlayer, boolean useCommissionerGeneratedPasscode) {
    showFragment(
        MediaPlaybackSubscribeToCurrentStateExampleFragment.newInstance(
            selectedCastingPlayer, useCommissionerGeneratedPasscode));
  }

  @Override
  public void handleContentLauncherSelected() {
    showFragment(ContentLauncherFragment.newInstance(tvCastingApp));
  }

  @Override
  public void handleCertTestLauncherSelected() {
    showFragment(CertTestFragment.newInstance(tvCastingApp));
  }

  @Override
  public void handleMediaPlaybackSelected() {
    showFragment(MediaPlaybackFragment.newInstance(tvCastingApp));
  }

  @Override
  public void handleDisconnect() {
    showFragment(
        GlobalCastingConstants.ChipCastingSimplified
            ? DiscoveryExampleFragment.newInstance()
            : CommissionerDiscoveryFragment.newInstance(tvCastingApp));
  }

  /**
   * The order is important, must first new TvCastingApp to load dynamic library, then
   * AndroidChipPlatform to prepare platform, then start ChipAppServer, then call init on
   * TvCastingApp
   */
  private boolean initJni() {
    tvCastingApp = TvCastingApp.getInstance();
    if (sLegacyJniInitialized) {
      return true;
    }

    tvCastingApp.setDACProvider(new com.chip.casting.util.DACProviderStub());

    AppParameters appParameters = new AppParameters();
    appParameters.setConfigurationManager(
        new PreferencesConfigurationManager(
            this.getApplicationContext(), "chip.platform.ConfigurationManager"));
    byte[] rotatingDeviceIdUniqueId =
        new byte[AppParameters.MIN_ROTATING_DEVICE_ID_UNIQUE_ID_LENGTH];
    new Random().nextBytes(rotatingDeviceIdUniqueId);
    appParameters.setRotatingDeviceIdUniqueId(rotatingDeviceIdUniqueId);
    appParameters.setSetupPasscode(GlobalCastingConstants.SetupPasscode);
    appParameters.setDiscriminator(GlobalCastingConstants.Discriminator);
    sLegacyJniInitialized = tvCastingApp.initApp(this.getApplicationContext(), appParameters);
    return sLegacyJniInitialized;
  }

  private void showFragment(Fragment fragment, boolean showOnBack) {
    Log.d(
        TAG,
        "showFragment() called with: "
            + fragment.getClass().getSimpleName()
            + ", and showOnBack: "
            + showOnBack);
    FragmentTransaction fragmentTransaction =
        getSupportFragmentManager()
            .beginTransaction()
            .replace(R.id.main_fragment_container, fragment, fragment.getClass().getSimpleName());
    if (showOnBack) {
      fragmentTransaction.addToBackStack(null);
    }

    fragmentTransaction.commit();
  }

  private void showFragment(Fragment fragment) {
    showFragment(fragment, true);
  }
}
