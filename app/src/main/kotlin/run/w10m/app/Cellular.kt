package run.w10m.app

import android.annotation.TargetApi
import android.content.Context
import android.content.pm.PackageManager
import android.os.Handler
import android.telephony.AccessNetworkConstants
import android.telephony.ServiceState
import android.telephony.SignalStrength
import android.telephony.SubscriptionManager
import android.telephony.TelephonyCallback
import android.telephony.TelephonyManager
import android.util.Log

/**
 * The phone's SIM cards, for the bars in Windows' status bar. `tell` gets the line when one of them changed:
 *
 * `C cards {service roaming bars radio network name}...`, as kernel/src/phone.hpp has it, in the order of their places in the phone,
 * without the empty ones.
 *
 * All of this Android tells every app, without a permission. Calls, messages, numbers and data stay with Android.
 *
 * Android 12 and later: the classes that it listens with are not there before, and there is no phone with a card here to try another way.
 */
@TargetApi(31)
class Cellular(private val context: Context, private val main: Handler, private val tell: (String) -> Unit) {
    private val phones = context.getSystemService(TelephonyManager::class.java)
    private val subscriptions = context.getSystemService(SubscriptionManager::class.java)
    private val there = context.packageManager.hasSystemFeature(PackageManager.FEATURE_TELEPHONY) && phones != null && subscriptions != null
    private val cards = arrayOfNulls<Card>(CARDS)
    private var said = ""
    private var listening = false

    private val changed = object : SubscriptionManager.OnSubscriptionsChangedListener() {
        override fun onSubscriptionsChanged() = look()
    }

    fun start() {
        if (!there) return
        listening = true
        attempt { subscriptions.addOnSubscriptionsChangedListener(main::post, changed) }
        look()
    }

    fun stop() {
        if (!listening) return
        listening = false
        attempt { subscriptions.removeOnSubscriptionsChangedListener(changed) }
        attempt { for (i in cards.indices) replace(i, null) }
        said = ""
    }

    /** Which cards there are. */
    fun look() = attempt {
        if (!listening) return
        val ids = (0 until phones.activeModemCount).mapNotNull { slot ->
            // One that waits for its PIN is none yet: Windows would ask for it, and could not pass it on.
            if (phones.getSimState(slot) == TelephonyManager.SIM_STATE_READY) subscriptions.getSubscriptionIds(slot)?.firstOrNull() else null
        }
        for (i in cards.indices) {
            val id = ids.getOrNull(i)
            if (cards[i]?.id != id) replace(i, id?.let(::Card))
        }
        say()
    }

    private fun replace(i: Int, card: Card?) {
        cards[i]?.let { it.phone.unregisterTelephonyCallback(it) }
        cards[i] = card
        card?.let { it.phone.registerTelephonyCallback(main::post, it) }
    }

    /** Windows does without the bars on a phone that refuses, or that has only a part of telephony. */
    private inline fun attempt(what: () -> Unit) {
        try {
            what()
        } catch (e: RuntimeException) {
            Log.w("Cellular", "the phone does not tell of its SIM cards: ${e.javaClass.simpleName}")
        }
    }

    private fun say() = attempt {
        val there = cards.filterNotNull()
        val line = "C ${there.size}" + there.joinToString("") { " ${it.state()}" }
        if (line != said) tell(line)
        said = line
    }

    private inner class Card(val id: Int) : TelephonyCallback(),
        TelephonyCallback.ServiceStateListener, TelephonyCallback.SignalStrengthsListener {
        val phone: TelephonyManager = phones.createForSubscriptionId(id)
        private var service: ServiceState? = null
        private var level = 0

        override fun onServiceStateChanged(state: ServiceState) {
            service = state
            if (this in cards) say()
        }

        override fun onSignalStrengthsChanged(strength: SignalStrength) {
            level = strength.level
            if (this in cards) say()
        }

        fun state(): String {
            val mobile = service?.networkRegistrationInfoList.orEmpty()
                .filter { it.transportType == AccessNetworkConstants.TRANSPORT_TYPE_WWAN && it.isRegistered }
            if (service?.state != ServiceState.STATE_IN_SERVICE && mobile.isEmpty()) return "0 0 0 0 - -"
            val radio = mobile.maxOfOrNull { radioOf(it.accessNetworkTechnology) } ?: 0
            val network = phone.networkOperator.orEmpty().takeIf { it.length in 5..6 } ?: "-"
            return "1 ${if (service?.roaming == true) 1 else 0} ${barsOf(level)} $radio $network ${hexOf(phone.networkOperatorName.orEmpty())}"
        }
    }

    companion object {
        /** So many cards Windows can show. */
        private const val CARDS = 2

        /** Android's level of 0 to 4 as Windows' 0 to 5 bars. */
        fun barsOf(level: Int) = (level.coerceIn(0, 4) * 5 + 2) / 4

        /** The generation; 0 for one that Windows does not know, as 5G. */
        private fun radioOf(technology: Int) = when (technology) {
            TelephonyManager.NETWORK_TYPE_GSM, TelephonyManager.NETWORK_TYPE_GPRS, TelephonyManager.NETWORK_TYPE_EDGE -> 2
            TelephonyManager.NETWORK_TYPE_UMTS, TelephonyManager.NETWORK_TYPE_HSDPA, TelephonyManager.NETWORK_TYPE_HSUPA,
            TelephonyManager.NETWORK_TYPE_HSPA, TelephonyManager.NETWORK_TYPE_HSPAP, TelephonyManager.NETWORK_TYPE_TD_SCDMA -> 3
            TelephonyManager.NETWORK_TYPE_LTE -> 4
            else -> 0
        }

        /** A name of up to 31 UTF-16 units in hexadecimal digits of UTF-8, as the kernel wants it. */
        fun hexOf(name: String): String {
            val cut = if (name.length > 31 && name[30].isHighSurrogate()) 30 else 31
            return name.take(cut).toByteArray().joinToString("") { "%02x".format(it) }.ifEmpty { "-" }
        }
    }
}
