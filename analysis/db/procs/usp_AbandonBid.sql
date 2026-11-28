-- ===========================================================
-- Title		:	usp_AbandonBid
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-04
-- Description	:	
-- ===========================================================
CREATE PROCEDURE dbo.usp_AbandonBid
(
	@SaleID					BIGINT,
	@BidID					BIGINT,
	@BidderPCID				BIGINT,
	@DeliveryID				BIGINT			OUTPUT,
	@MarketStatementTitle	NVARCHAR(64)	OUTPUT,
	@MarketStatementBody	NVARCHAR(512)	OUTPUT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	SELECT	@DeliveryID				= 0,
			@MarketStatementTitle	= NULL,
			@MarketStatementBody	= NULL;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1,
			@ERR_TOP_BIDDER		INT = 2;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@SaleID, -1) <= 0
				OR	ISNULL(@BidID, -1) <= 0
				OR	ISNULL(@BidderPCID, -1) <= 0	)
			RAISERROR(N'invalid parameter, saleId:0x%I64X, bidId:0x%I64X, bidderPcId:0x%I64X', 16, @ERR_FAILURE, @SaleID, @BidID, @BidderPCID);
		
		DECLARE	@topBidID		BIGINT	= 0,
				@topBidderPCID	BIGINT	= 0;

		SELECT	@topBidID		= ISNULL(TopBidID, 0),
				@topBidderPCID	= ISNULL(TopBidderPCID, 0)
		FROM	dbo.Sale
		WHERE	SaleID		= @SaleID
		AND		SaleType	= 1		-- °æ¸Å
		AND		SellerPCID	!= @BidderPCID
		AND		SaleStatus	= 2;	-- ÆÇ¸Å Áß
		IF	(@@ROWCOUNT != 1)
			RAISERROR(N'there is no such sale, saleId:0x%I64X, bidderPcId:0x%I64X', 16, @ERR_FAILURE, @SaleID, @BidderPCID);
		
		IF	(	@topBidID = @BidID
				OR	@topBidderPCID = @BidderPCID	)
			RAISERROR(N'top bidder, saleId:0x%I64X, bidId:0x%I64X, bidderPcId:0x%I64X, topBidId:0x%I64X, topBidderPcId:0x%I64X', 16, @ERR_TOP_BIDDER, @SaleID, @BidID, @BidderPCID, @topBidID, @topBidderPCID);
		
		DECLARE	@bidData	TABLE
		(
			BidderPawnID	BIGINT			NOT NULL,
			BidderWID		SMALLINT		NOT NULL,
			BidderName		NVARCHAR(32)	NOT NULL,
			BidPrice		BIGINT			NOT NULL
		);
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			DECLARE	@bidPrice		BIGINT	 = 0,
					@currentTime	DATETIME = GETDATE();
			
			UPDATE	dbo.Bid
			SET		@bidPrice				= BidPrice,
					BidStatus				= 6,	-- ÀÔÂû Æ÷±â
					LastStatusUpdateTime	= @currentTime
			OUTPUT	DELETED.PawnID,
					DELETED.BidderWID,
					DELETED.BidderName,
					DELETED.BidPrice
			INTO	@bidData
			WHERE	BidID		= @BidID
			AND		SaleID		= @SaleID
			AND		BidderPCID	= @BidderPCID
			AND		BidStatus	= 2;	-- ÀÔÂû Áß
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'there is no such bid, saleId:0x%I64X, bidId:0x%I64X, bidderPcId:0x%I64X', 16, @ERR_FAILURE, @SaleID, @BidID, @BidderPCID);
			
			-- Money
			SET	@MarketStatementTitle	= dbo.ufn_GetMarketStatementTitle(	@SaleID	);
			SET	@MarketStatementbody	= dbo.ufn_GetMarketStatementBody(	@SaleID, 
																			@bidPrice, 
																			NULL, 
																			NULL, 
																			NULL, 
																			NULL		);
			INSERT INTO dbo.Delivery(
				DeliveryReason,
				SaleID,
				SaleType,
				PawnID,
				PawnOwnerServiceID,
				PawnOwnerWID,
				PawnOwnerPCID,
				PawnOwnerName,
				RecipientWID,
				RecipientPCID,
				RecipientName,
				MarketStatementTitle,
				MarketStatementBody,
				ItemID,
				MoneyAmount,
				JobStatus,
				RegistrationTime,
				LastStatusUpdateTime
			)
			SELECT	7,	-- ÀÔÂû Æ÷±â
					@SaleID,
					1,	-- °æ¸Å
					-- Pawn Owner
					BidderPawnID,
					@BidID,
					BidderWID,
					@BidderPCID,
					BidderName,
					-- Recipient
					BidderWID,
					@BidderPCID,
					BidderName,
					@MarketStatementTitle,
					@MarketStatementBody,
					-- Item
					NULL,
					BidPrice,
					1,	-- ¹è¼Û ÁØºñ
					@currentTime,
					@currentTime
			FROM	@bidData;
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'failed to register money delivery, saleId:0x%I64X, bidId:0x%I64X, bidderPcId:0x%I64X', 16, @ERR_FAILURE, @SaleID, @BidID, @BidderPCID);
			
			SET	@DeliveryID = SCOPE_IDENTITY();
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			COMMIT;
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
