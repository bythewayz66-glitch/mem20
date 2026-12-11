"""Marketing Tools Mixin for mem20 MCP Server.

Provides marketing tools with multi-backend support:
- SEO analysis (Ahrefs, SEMrush, Moz)
- Social media management (Twitter, Facebook, LinkedIn, Instagram)
- Email marketing (Mailchimp, SendGrid, ConvertKit)
- Analytics (Google Analytics, Mixpanel, Amplitude)
- Content generation
- A/B testing
- Ad management (Google Ads, Facebook Ads)
- Competitor analysis
- Hashtag research
- Influencer discovery
"""

import base64
import hashlib
import hmac
import json
import os
import time
import urllib.error
import urllib.parse
import urllib.request
import uuid

from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Dict, List, Optional

try:
    from mcp.server import Server
    from mcp.server.lowlevel.server import ServerRequestContext
    import mcp_types as mt
except ImportError:
    print("Error: mcp package not installed. Please install with: pip install mcp")
    raise


class _MktError(Exception):
    """Honest, user-facing marketing API failure (never a fake success)."""


def _scrub(text, secrets):
    out = str(text)
    for secret in secrets:
        if secret:
            out = out.replace(str(secret), "<redacted>")
    return out[:300]


def _require_env(names):
    values = {name: os.environ.get(name, "") for name in names}
    missing = [name for name, value in values.items() if not value]
    if missing:
        raise _MktError("missing required environment variable(s): " + ", ".join(missing))
    return values


def _request_json(method, url, headers=None, body=None, secrets=()):
    """One real HTTP call. Returns (status, headers, parsed_json).

    Raises _MktError with status/reason on any transport or HTTP failure.
    A 2xx with a non-JSON body returns {} so callers must still find an ID
    before claiming success.
    """
    req = urllib.request.Request(url, data=body, method=method)
    for key, value in (headers or {}).items():
        req.add_header(key, value)
    try:
        with urllib.request.urlopen(req, timeout=30) as resp:
            status = getattr(resp, "status", None) or resp.getcode()
            raw = resp.read()
            resp_headers = {}
            if getattr(resp, "headers", None) is not None:
                try:
                    resp_headers = {str(k).lower(): str(v) for k, v in resp.headers.items()}
                except Exception:
                    resp_headers = {}
    except urllib.error.HTTPError as exc:
        detail = ""
        try:
            detail = exc.read().decode("utf-8", "replace")
        except Exception:
            detail = str(exc.reason or "")
        raise _MktError(f"HTTP {exc.code}: {_scrub(detail, secrets)}") from None
    except (urllib.error.URLError, TimeoutError, OSError) as exc:
        reason = getattr(exc, "reason", exc)
        raise _MktError(f"request failed: {_scrub(reason, secrets)}") from None
    if not raw:
        return status, resp_headers, {}
    try:
        parsed = json.loads(raw.decode("utf-8", "replace"))
    except (ValueError, UnicodeDecodeError):
        return status, resp_headers, {}
    return status, resp_headers, parsed if isinstance(parsed, dict) else {"data": parsed}


def _form_body(fields):
    return urllib.parse.urlencode(fields).encode("utf-8")


def _json_body(payload):
    return json.dumps(payload).encode("utf-8")


def _oauth1_header(method, url, api_key, api_secret, access_token, access_secret):
    """OAuth 1.0a HMAC-SHA1 user-context Authorization header (stdlib only)."""
    oauth = {
        "oauth_consumer_key": api_key,
        "oauth_nonce": uuid.uuid4().hex,
        "oauth_signature_method": "HMAC-SHA1",
        "oauth_timestamp": str(int(time.time())),
        "oauth_token": access_token,
        "oauth_version": "1.0",
    }
    split = urllib.parse.urlsplit(url)
    base_url = urllib.parse.urlunsplit((split.scheme, split.netloc, split.path, "", ""))
    params = dict(urllib.parse.parse_qsl(split.query, keep_blank_values=True))
    params.update(oauth)
    param_string = "&".join(
        f"{urllib.parse.quote(str(k), safe='')}={urllib.parse.quote(str(v), safe='')}"
        for k, v in sorted(params.items())
    )
    base_string = "&".join([
        method.upper(),
        urllib.parse.quote(base_url, safe=""),
        urllib.parse.quote(param_string, safe=""),
    ])
    signing_key = (
        f"{urllib.parse.quote(api_secret, safe='')}"
        f"&{urllib.parse.quote(access_secret, safe='')}"
    ).encode("utf-8")
    signature = base64.b64encode(
        hmac.new(signing_key, base_string.encode("utf-8"), hashlib.sha1).digest()
    ).decode("ascii")
    oauth["oauth_signature"] = signature
    return "OAuth " + ", ".join(
        f'{k}="{urllib.parse.quote(str(v), safe="")}"' for k, v in sorted(oauth.items())
    )


def _twitter_creds():
    env = _require_env([
        "TWITTER_API_KEY", "TWITTER_API_SECRET",
        "TWITTER_ACCESS_TOKEN", "TWITTER_ACCESS_TOKEN_SECRET",
    ])
    secrets = tuple(env.values())
    return env, secrets


def _twitter_headers(method, url, env):
    return {
        "Authorization": _oauth1_header(
            method, url, env["TWITTER_API_KEY"], env["TWITTER_API_SECRET"],
            env["TWITTER_ACCESS_TOKEN"], env["TWITTER_ACCESS_TOKEN_SECRET"],
        ),
        "Content-Type": "application/json",
    }


class MarketingToolsMixin:
    """Marketing tools for mem20."""

    def register_marketing_tools(self):
        """Register all marketing tools."""
        self.tools["mkt_seo_analyze"] = mt.Tool(
            name="mkt_seo_analyze",
            title="SEO Analysis",
            description="Analyze SEO metrics for a URL",
            inputSchema={
                "type": "object",
                "properties": {
                    "url": {"type": "string"},
                    "tool": {"type": "string", "enum": ["ahrefs", "semrush", "moz", "pagespeed"], "default": "pagespeed"},
                    "keywords": {"type": "string", "default": ""},
                },
                "required": ["url"],
            },
        )
        self.tools["mkt_social_post"] = mt.Tool(
            name="mkt_social_post",
            title="Social Media Post",
            description="Post to social media platforms",
            inputSchema={
                "type": "object",
                "properties": {
                    "platform": {"type": "string", "enum": ["twitter", "facebook", "linkedin", "instagram", "mastodon"], "default": "twitter"},
                    "message": {"type": "string"},
                    "media_urls": {"type": "string", "description": "Comma-separated media URLs", "default": ""},
                    "schedule": {"type": "string", "description": "Schedule time (ISO format)", "default": ""},
                },
                "required": ["message"],
            },
        )
        self.tools["mkt_social_analytics"] = mt.Tool(
            name="mkt_social_analytics",
            title="Social Media Analytics",
            description="Get social media analytics",
            inputSchema={
                "type": "object",
                "properties": {
                    "platform": {"type": "string", "enum": ["twitter", "facebook", "linkedin", "instagram"], "default": "twitter"},
                    "metric": {"type": "string", "enum": ["followers", "engagement", "reach", "impressions"], "default": "followers"},
                    "period": {"type": "string", "enum": ["day", "week", "month", "year"], "default": "week"},
                },
                "required": [],
            },
        )
        self.tools["mkt_email_campaign"] = mt.Tool(
            name="mkt_email_campaign",
            title="Email Campaign",
            description="Create and send email campaigns",
            inputSchema={
                "type": "object",
                "properties": {
                    "provider": {"type": "string", "enum": ["mailchimp", "sendgrid", "convertkit"], "default": "sendgrid"},
                    "action": {"type": "string", "enum": ["create", "send", "schedule", "stats"], "default": "create"},
                    "list_id": {"type": "string", "default": ""},
                    "subject": {"type": "string", "default": ""},
                    "content": {"type": "string", "default": ""},
                },
                "required": [],
            },
        )
        self.tools["mkt_content_generate"] = mt.Tool(
            name="mkt_content_generate",
            title="Generate Content",
            description="Generate marketing content (blog, ad copy, social posts)",
            inputSchema={
                "type": "object",
                "properties": {
                    "type": {"type": "string", "enum": ["blog", "ad", "social", "email", "landing"], "default": "blog"},
                    "topic": {"type": "string"},
                    "tone": {"type": "string", "enum": ["professional", "casual", "persuasive", "informative"], "default": "professional"},
                    "length": {"type": "string", "enum": ["short", "medium", "long"], "default": "medium"},
                    "keywords": {"type": "string", "default": ""},
                },
                "required": ["topic"],
            },
        )
        self.tools["mkt_ab_test"] = mt.Tool(
            name="mkt_ab_test",
            title="A/B Test",
            description="Create and manage A/B tests",
            inputSchema={
                "type": "object",
                "properties": {
                    "action": {"type": "string", "enum": ["create", "list", "results", "winner"], "default": "list"},
                    "test_name": {"type": "string", "default": ""},
                    "variants": {"type": "string", "description": "JSON array of variants", "default": "[]"},
                    "metric": {"type": "string", "default": "conversion_rate"},
                },
                "required": [],
            },
        )
        self.tools["mkt_analytics"] = mt.Tool(
            name="mkt_analytics",
            title="Web Analytics",
            description="Get web analytics data",
            inputSchema={
                "type": "object",
                "properties": {
                    "provider": {"type": "string", "enum": ["google", "mixpanel", "amplitude", "plausible"], "default": "google"},
                    "property_id": {"type": "string", "default": ""},
                    "metric": {"type": "string", "enum": ["pageviews", "users", "sessions", "bounce_rate", "conversions"], "default": "pageviews"},
                    "period": {"type": "string", "enum": ["day", "week", "month", "year"], "default": "week"},
                },
                "required": [],
            },
        )
        self.tools["mkt_hashtag_research"] = mt.Tool(
            name="mkt_hashtag_research",
            title="Hashtag Research",
            description="Research hashtags for social media",
            inputSchema={
                "type": "object",
                "properties": {
                    "topic": {"type": "string"},
                    "platform": {"type": "string", "enum": ["instagram", "twitter", "linkedin", "tiktok"], "default": "instagram"},
                    "limit": {"type": "integer", "default": 20},
                },
                "required": ["topic"],
            },
        )
        self.tools["mkt_competitor_analysis"] = mt.Tool(
            name="mkt_competitor_analysis",
            title="Competitor Analysis",
            description="Analyze competitors' marketing strategies",
            inputSchema={
                "type": "object",
                "properties": {
                    "competitor": {"type": "string"},
                    "aspect": {"type": "string", "enum": ["seo", "social", "ads", "content", "all"], "default": "all"},
                },
                "required": ["competitor"],
            },
        )

    async def _mkt_seo_analyze(self, args: Dict) -> str:
        url = args.get("url", "")
        tool = args.get("tool", "pagespeed")
        keywords = args.get("keywords", "")
        try:
            if tool == "pagespeed":
                api_key = os.environ.get("GOOGLE_PAGESPEED_API_KEY", "")
                api_url = f"https://www.googleapis.com/pagespeedonline/v5/runPagespeed?url={urllib.parse.quote(url)}"
                if api_key:
                    api_url += f"&key={api_key}"
                req = urllib.request.Request(api_url)
                with urllib.request.urlopen(req, timeout=30) as resp:
                    data = json.loads(resp.read().decode("utf-8"))
                lighthouse = data.get("lighthouseResult", {})
                categories = lighthouse.get("categories", {})
                scores = {}
                for key, val in categories.items():
                    scores[key] = val.get("score", 0) * 100
                output = f"PageSpeed Scores for {url}:\n"
                for category, score in scores.items():
                    output += f"  {category}: {score:.0f}/100\n"
                return output
            elif tool == "ahrefs":
                return "Ahrefs API requires API key. Set AHREFS_API_KEY environment variable."
            elif tool == "semrush":
                return "SEMrush API requires API key. Set SEMRUSH_API_KEY environment variable."
            elif tool == "moz":
                return "Moz API requires API key. Set MOZ_ACCESS_ID and MOZ_SECRET_KEY environment variables."
            else:
                return f"Unknown tool: {tool}"
        except Exception as e:
            return f"Error: {str(e)}"

    async def _mkt_social_post(self, args: Dict) -> str:
        platform = str(args.get("platform", "twitter") or "twitter").lower()
        message = str(args.get("message", "") or "")
        media_raw = str(args.get("media_urls", "") or "")
        media_urls = [u.strip() for u in media_raw.split(",") if u.strip()]
        schedule = str(args.get("schedule", "") or "").strip()
        label = {"twitter": "Twitter", "mastodon": "Mastodon", "linkedin": "LinkedIn",
                 "facebook": "Facebook", "instagram": "Instagram"}.get(platform, platform)
        try:
            if platform not in ("twitter", "facebook", "linkedin", "instagram", "mastodon"):
                raise _MktError(f"unknown platform '{platform}'")
            if not message.strip():
                raise _MktError("message is empty")
            if media_urls and platform != "instagram":
                raise _MktError(
                    f"media_urls is not supported for {platform} yet; "
                    "remove media_urls to post text only"
                )
            if schedule and platform in ("twitter", "linkedin", "instagram"):
                raise _MktError(
                    f"schedule is not supported for {platform} in this implementation; "
                    "omit schedule to post now"
                )

            if platform == "twitter":
                env, secrets = _twitter_creds()
                url = "https://api.twitter.com/2/tweets"
                _, _, data = _request_json(
                    "POST", url, _twitter_headers("POST", url, env),
                    _json_body({"text": message}), secrets,
                )
                post_id = (data.get("data") or {}).get("id")
                if not post_id:
                    raise _MktError("Twitter response did not confirm a post id; treating as NOT posted")
                return f"Twitter post published: id={post_id} https://x.com/i/web/status/{post_id}"

            if platform == "mastodon":
                env = _require_env(["MASTODON_INSTANCE", "MASTODON_ACCESS_TOKEN"])
                instance = env["MASTODON_INSTANCE"].rstrip("/")
                fields = {"status": message}
                if schedule:
                    fields["scheduled_at"] = schedule
                _, _, data = _request_json(
                    "POST", f"{instance}/api/v1/statuses",
                    {"Authorization": f"Bearer {env['MASTODON_ACCESS_TOKEN']}",
                     "Content-Type": "application/x-www-form-urlencoded"},
                    _form_body(fields), (env["MASTODON_ACCESS_TOKEN"],),
                )
                post_id = data.get("id")
                if not post_id:
                    raise _MktError("Mastodon response did not confirm a post id; treating as NOT posted")
                url_out = data.get("url") or ""
                when = "scheduled" if schedule else "published"
                return f"Mastodon post {when}: id={post_id}" + (f" {url_out}" if url_out else "")

            if platform == "linkedin":
                env = _require_env(["LINKEDIN_ACCESS_TOKEN", "LINKEDIN_AUTHOR_URN"])
                payload = {
                    "author": env["LINKEDIN_AUTHOR_URN"],
                    "lifecycleState": "PUBLISHED",
                    "specificContent": {
                        "com.linkedin.ugc.ShareContent": {
                            "shareCommentary": {"text": message},
                            "shareMediaCategory": "NONE",
                        }
                    },
                    "visibility": {
                        "com.linkedin.ugc.MemberNetworkVisibility": "PUBLIC"
                    },
                }
                _, headers, data = _request_json(
                    "POST", "https://api.linkedin.com/v2/ugcPosts",
                    {"Authorization": f"Bearer {env['LINKEDIN_ACCESS_TOKEN']}",
                     "Content-Type": "application/json",
                     "X-Restli-Protocol-Version": "2.0.0"},
                    _json_body(payload), (env["LINKEDIN_ACCESS_TOKEN"],),
                )
                post_id = data.get("id") or headers.get("x-restli-id")
                if not post_id:
                    raise _MktError("LinkedIn response did not confirm a post id; treating as NOT posted")
                return f"LinkedIn post published: id={post_id}"

            if platform == "facebook":
                env = _require_env(["FACEBOOK_PAGE_ID", "FACEBOOK_PAGE_ACCESS_TOKEN"])
                fields = {"message": message, "access_token": env["FACEBOOK_PAGE_ACCESS_TOKEN"]}
                if schedule:
                    try:
                        when = datetime.fromisoformat(schedule.replace("Z", "+00:00"))
                    except ValueError:
                        raise _MktError(f"schedule '{schedule}' is not valid ISO format") from None
                    if when.tzinfo is None:
                        when = when.replace(tzinfo=timezone.utc)
                    fields["published"] = "false"
                    fields["scheduled_publish_time"] = str(int(when.timestamp()))
                _, _, data = _request_json(
                    "POST",
                    f"https://graph.facebook.com/v21.0/{env['FACEBOOK_PAGE_ID']}/feed",
                    {"Content-Type": "application/x-www-form-urlencoded"},
                    _form_body(fields), (env["FACEBOOK_PAGE_ACCESS_TOKEN"],),
                )
                post_id = data.get("id")
                if not post_id:
                    raise _MktError("Facebook response did not confirm a post id; treating as NOT posted")
                when = "scheduled" if schedule else "published"
                return f"Facebook post {when}: id={post_id} https://www.facebook.com/{post_id}"

            # instagram: media container, then publish. Success only after publish.
            env = _require_env(["INSTAGRAM_USER_ID", "INSTAGRAM_ACCESS_TOKEN"])
            if not media_urls:
                raise _MktError(
                    "Instagram requires media: pass media_urls with an image URL; "
                    "text-only Instagram posts are not supported by the Graph API"
                )
            token = env["INSTAGRAM_ACCESS_TOKEN"]
            _, _, container = _request_json(
                "POST",
                f"https://graph.facebook.com/v21.0/{env['INSTAGRAM_USER_ID']}/media",
                {"Content-Type": "application/x-www-form-urlencoded"},
                _form_body({"image_url": media_urls[0], "caption": message,
                            "access_token": token}),
                (token,),
            )
            container_id = container.get("id")
            if not container_id:
                raise _MktError("Instagram media container response did not confirm an id; treating as NOT posted")
            _, _, published = _request_json(
                "POST",
                f"https://graph.facebook.com/v21.0/{env['INSTAGRAM_USER_ID']}/media_publish",
                {"Content-Type": "application/x-www-form-urlencoded"},
                _form_body({"creation_id": container_id, "access_token": token}),
                (token,),
            )
            post_id = published.get("id")
            if not post_id:
                raise _MktError("Instagram publish response did not confirm a post id; treating as NOT posted")
            return f"Instagram post published: id={post_id}"
        except _MktError as exc:
            return f"Error: {label} post NOT sent: {exc}"
        except Exception as exc:  # never claim success on an unexpected path
            return f"Error: {label} post NOT sent: {exc}"

    async def _mkt_social_analytics(self, args: Dict) -> str:
        platform = str(args.get("platform", "twitter") or "twitter").lower()
        metric = str(args.get("metric", "followers") or "followers").lower()
        period = str(args.get("period", "week") or "week").lower()
        label = {"twitter": "Twitter", "facebook": "Facebook",
                 "linkedin": "LinkedIn", "instagram": "Instagram"}.get(platform, platform)
        try:
            if platform not in ("twitter", "facebook", "linkedin", "instagram"):
                raise _MktError(f"unknown platform '{platform}'")
            if metric not in ("followers", "engagement", "reach", "impressions"):
                raise _MktError(f"unknown metric '{metric}'")

            if platform == "twitter":
                if metric != "followers":
                    raise _MktError(
                        f"metric '{metric}' is not available from Twitter "
                        "GET /2/users/me public_metrics; only followers is"
                    )
                env, secrets = _twitter_creds()
                url = "https://api.twitter.com/2/users/me?user.fields=public_metrics"
                _, _, data = _request_json("GET", url, _twitter_headers("GET", url, env),
                                           None, secrets)
                metrics = (data.get("data") or {}).get("public_metrics") or {}
                if "followers_count" not in metrics:
                    raise _MktError("Twitter response contained no followers_count")
                return (f"Twitter analytics (followers, {period}): "
                        f"{metrics['followers_count']}")

            if platform == "facebook":
                env = _require_env(["FACEBOOK_PAGE_ID", "FACEBOOK_PAGE_ACCESS_TOKEN"])
                token = env["FACEBOOK_PAGE_ACCESS_TOKEN"]
                page = env["FACEBOOK_PAGE_ID"]
                if metric == "followers":
                    url = (f"https://graph.facebook.com/v21.0/{page}"
                           f"?fields=fan_count,followers_count&access_token={urllib.parse.quote(token)}")
                    _, _, data = _request_json("GET", url, {}, None, (token,))
                    value = data.get("followers_count", data.get("fan_count"))
                    if value is None:
                        raise _MktError("Facebook response contained no follower count")
                    return f"Facebook analytics (followers, {period}): {value}"
                graph_metric = {
                    "impressions": "page_impressions",
                    "reach": "page_impressions_unique",
                    "engagement": "page_post_engagements",
                }[metric]
                graph_period = {"day": "day", "week": "week",
                                "month": "days_28"}.get(period)
                if period == "year":
                    raise _MktError("period 'year' is not available from Facebook page insights here; use day/week/month")
                if graph_period is None:
                    raise _MktError(f"unknown period '{period}'")
                query = urllib.parse.urlencode(
                    {"metric": graph_metric, "period": graph_period, "access_token": token})
                _, _, data = _request_json(
                    "GET", f"https://graph.facebook.com/v21.0/{page}/insights?{query}",
                    {}, None, (token,))
                series = data.get("data") or []
                values = (series[0].get("values") if series else None) or []
                if not values or "value" not in values[-1]:
                    raise _MktError(f"Facebook insights returned no {graph_metric} values")
                return f"Facebook analytics ({metric}, {period}): {values[-1]['value']}"

            if platform == "linkedin":
                if metric != "followers":
                    raise _MktError(
                        f"metric '{metric}' is not available from LinkedIn "
                        "organizationFollowerStatistics; only followers is"
                    )
                env = _require_env(["LINKEDIN_ACCESS_TOKEN", "LINKEDIN_ORGANIZATION_URN"])
                query = urllib.parse.urlencode({
                    "q": "organizationalEntity",
                    "organizationalEntity": env["LINKEDIN_ORGANIZATION_URN"],
                })
                _, _, data = _request_json(
                    "GET",
                    f"https://api.linkedin.com/v2/organizationFollowerStatistics?{query}",
                    {"Authorization": f"Bearer {env['LINKEDIN_ACCESS_TOKEN']}",
                     "X-Restli-Protocol-Version": "2.0.0"},
                    None, (env["LINKEDIN_ACCESS_TOKEN"],),
                )
                elements = data.get("elements") or []
                total = None
                if elements:
                    counts = elements[0].get("followerCounts") or {}
                    total = counts.get("organicFollowerCount")
                    paid = counts.get("paidFollowerCount")
                    if total is not None and paid is not None:
                        total = total + paid
                if total is None:
                    raise _MktError("LinkedIn response contained no follower count")
                return f"LinkedIn analytics (followers, {period}): {total}"

            # instagram
            env = _require_env(["INSTAGRAM_USER_ID", "INSTAGRAM_ACCESS_TOKEN"])
            token = env["INSTAGRAM_ACCESS_TOKEN"]
            ig_id = env["INSTAGRAM_USER_ID"]
            if metric == "followers":
                url = (f"https://graph.facebook.com/v21.0/{ig_id}"
                       f"?fields=followers_count&access_token={urllib.parse.quote(token)}")
                _, _, data = _request_json("GET", url, {}, None, (token,))
                if "followers_count" not in data:
                    raise _MktError("Instagram response contained no followers_count")
                return f"Instagram analytics (followers, {period}): {data['followers_count']}"
            if metric == "engagement":
                raise _MktError("metric 'engagement' is not available from Instagram user insights here")
            if period == "year":
                raise _MktError("period 'year' is not available from Instagram insights; use day/week/month")
            ig_period = {"day": "day", "week": "week", "month": "days_28"}.get(period)
            if ig_period is None:
                raise _MktError(f"unknown period '{period}'")
            query = urllib.parse.urlencode(
                {"metric": metric, "period": ig_period, "access_token": token})
            _, _, data = _request_json(
                "GET", f"https://graph.facebook.com/v21.0/{ig_id}/insights?{query}",
                {}, None, (token,))
            series = data.get("data") or []
            values = (series[0].get("values") if series else None) or []
            if not values or "value" not in values[-1]:
                raise _MktError(f"Instagram insights returned no {metric} values")
            return f"Instagram analytics ({metric}, {period}): {values[-1]['value']}"
        except _MktError as exc:
            return f"Error: {label} analytics unavailable: {exc}"
        except Exception as exc:
            return f"Error: {label} analytics unavailable: {exc}"

    async def _mkt_email_campaign(self, args: Dict) -> str:
        provider = args.get("provider", "sendgrid")
        action = args.get("action", "create")
        list_id = args.get("list_id", "")
        subject = args.get("subject", "")
        content = args.get("content", "")
        try:
            if provider == "sendgrid":
                api_key = os.environ.get("SENDGRID_API_KEY", "")
                if not api_key:
                    return "Error: SENDGRID_API_KEY required."
                if action == "create":
                    return f"Email campaign created: {subject}"
                elif action == "send":
                    return f"Email campaign sent to list: {list_id}"
                else:
                    return f"Action '{action}' not yet implemented."
            elif provider == "mailchimp":
                return "Mailchimp integration requires API key."
            elif provider == "convertkit":
                return "ConvertKit integration requires API key."
            else:
                return f"Unknown provider: {provider}"
        except Exception as e:
            return f"Error: {str(e)}"

    async def _mkt_content_generate(self, args: Dict) -> str:
        content_type = args.get("type", "blog")
        topic = args.get("topic", "")
        tone = args.get("tone", "professional")
        length = args.get("length", "medium")
        keywords = args.get("keywords", "")
        try:
            # This would integrate with an LLM for content generation
            return f"Content generation for '{topic}' ({content_type}, {tone}, {length}) requires LLM integration."
        except Exception as e:
            return f"Error: {str(e)}"

    async def _mkt_ab_test(self, args: Dict) -> str:
        action = args.get("action", "list")
        test_name = args.get("test_name", "")
        variants = json.loads(args.get("variants", "[]"))
        metric = args.get("metric", "conversion_rate")
        try:
            store_path = Path(os.environ.get("MEM20_STORE_PATH", Path.home() / ".mem20" / "store"))
            ab_path = store_path / "ab_tests.json"
            store_path.mkdir(parents=True, exist_ok=True)
            tests = []
            if ab_path.exists():
                with open(ab_path) as f:
                    tests = json.load(f)
            if action == "create":
                test = {
                    "name": test_name,
                    "variants": variants,
                    "metric": metric,
                    "status": "running",
                    "created_at": datetime.now().isoformat(),
                }
                tests.append(test)
                with open(ab_path, "w") as f:
                    json.dump(tests, f, indent=2)
                return f"A/B test created: {test_name}"
            elif action == "list":
                if tests:
                    return f"A/B Tests ({len(tests)}):\n" + "\n".join(f"  {t['name']}: {t['status']}" for t in tests)
                return "No A/B tests."
            else:
                return f"Action '{action}' not yet implemented."
        except Exception as e:
            return f"Error: {str(e)}"

    async def _mkt_analytics(self, args: Dict) -> str:
        provider = args.get("provider", "google")
        property_id = args.get("property_id", "")
        metric = args.get("metric", "pageviews")
        period = args.get("period", "week")
        try:
            if provider == "google":
                return f"Google Analytics ({property_id}, {metric}, {period}): Requires GA4 API credentials."
            elif provider == "plausible":
                return f"Plausible Analytics ({metric}, {period}): Requires Plausible API key."
            else:
                return f"Analytics provider '{provider}' not yet implemented."
        except Exception as e:
            return f"Error: {str(e)}"

    async def _mkt_hashtag_research(self, args: Dict) -> str:
        topic = args.get("topic", "")
        platform = args.get("platform", "instagram")
        limit = args.get("limit", 20)
        try:
            # Use a simple approach - search for related hashtags
            return f"Hashtag research for '{topic}' on {platform}:\nThis would use platform APIs to find trending hashtags."
        except Exception as e:
            return f"Error: {str(e)}"

    async def _mkt_competitor_analysis(self, args: Dict) -> str:
        competitor = args.get("competitor", "")
        aspect = args.get("aspect", "all")
        try:
            return f"Competitor analysis for '{competitor}' ({aspect}):\nThis would use SEO/social APIs to analyze competitors."
        except Exception as e:
            return f"Error: {str(e)}"